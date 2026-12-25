#include "bubble/assets/asset_registry.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/navigation/navigation.hpp"
#include "bubble/physics/physics.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scripts/script_api.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"
#include "walk_mesh.hpp"
#include <DetourObstacleAvoidance.h>

namespace bubble
{
namespace
{
using namespace navigation;

// A corner this near is turned at.
constexpr f32 cCornerReach = 0.1f;
// Seconds between looking for a way again, when nothing asks for it sooner.
constexpr f32 cPathEvery = 0.25f;
// Seconds an agent off every navmesh waits to come down on one.
constexpr f32 cLostAfter = 2.0f;
// An agent held up this many seconds in a row, one after another, gives up.
constexpr u32 cStuckAfter = 3;
constexpr i32 cMostCircles = 6;
constexpr i32 cMostWalls = 16;

f32 Flat( vec3 way )
{
    return glm::length( vec2( way.x, way.z ) );
}

vec3 Level( vec3 way )
{
    return { way.x, 0.0f, way.z };
}

// Of an agent, between steps; whole in a snapshot.
struct AgentRun
{
    opt<vec3> mTargetMaybe;
    // The way to mPlannedTo, and the corner it goes to now.
    vector<vec3> mWay;
    u32 mNext = 0;
    bool mWhole = false;
    vec3 mPlannedTo{ 0.0f };
    f32 mSincePlanned = 0;
    // The build of the navmeshes it was found on; 0 is none.
    u64 mBuild = 0;
    vec3 mVelocity{ 0.0f };
    // How long it has been on no navmesh.
    f32 mLost = 0;
    // Where it was when last looked whether it gets on.
    vec3 mSeenAt{ 0.0f };
    f32 mSinceSeen = 0;
    u32 mStuck = 0;

    void Stop()
    {
        mTargetMaybe.reset();
        mWay.clear();
        mNext = 0;
        mBuild = 0;
        mLost = 0;
        mStuck = 0;
    }

    // Along the way from `position`.
    f32 Remaining( vec3 position ) const
    {
        f32 remaining = 0;
        vec3 at = position;
        for ( size_t corner = mNext; corner < mWay.size(); ++corner )
        {
            remaining += Flat( mWay[corner] - at );
            at = mWay[corner];
        }
        return remaining;
    }
};

// Of an obstacle: where it was seen last and for how long, and where it is
// in the way.
struct ObstacleRun
{
    mat4 mSeen{ 1.0f };
    f32 mStill = 0;
    opt<mat4> mPlacedMaybe;
};

class NavigationSnapshot final : public ModuleSnapshot
{
public:
    vector<pair<Entity, AgentRun>> mAgents;
    vector<pair<Entity, ObstacleRun>> mObstacles;
    u64 mBuilds = 0;
};

// Whether a thing is where it was, but for a solver's trembling.
bool SamePlace( const mat4& a, const mat4& b )
{
    for ( int axis = 0; axis < 3; ++axis )
        if ( glm::length( vec3( a[axis] - b[axis] ) ) > 0.02f )
            return false;
    return glm::length( vec3( a[3] - b[3] ) ) < 0.02f;
}

class Navigation final : public Module, public NavigationWorld
{
public:
    Navigation( World& world, AssetRegistry& assets ) : mWorld( world ), mAssets( assets )
    {
        const auto touch = [this]( Entity entity ) { Touch( entity ); };
        Watch<BoxCollider>( { "size"_n }, touch );
        Watch<SphereCollider>( { "radius"_n }, touch );
        Watch<CapsuleCollider>( { "radius"_n, "height"_n }, touch );
        Watch<ConvexCollider>( { "model"_n }, touch );
        Watch<MeshCollider>( { "model"_n }, touch );
        Watch<Collision>( { "layer"_n, "trigger"_n }, touch );
        Watch<Transform>( { "position"_n, "rotation"_n, "scale"_n }, touch );
        // Each of these says whether the colliders under it stand still.
        Watch<RigidBody>( {}, touch );
        Watch<CharacterController>( {}, touch );
        Watch<NavObstacle>( {}, touch );
        world.OnRemoved<NavObstacle>( [this]( Entity entity ) { mObstacles.erase( entity ); } );
        Watch<Navmesh>( { "size"_n, "radius"_n, "height"_n, "max_slope"_n, "step_height"_n, "cell"_n, "ignores"_n },
                        [this]( Entity ) { mNavmeshesTouched = true; } );
        world.OnAdded<NavAgent>( [this]( Entity entity ) {
            Touch( entity );
            CheckAgent( entity );
        } );
        world.OnRemoved<NavAgent>( [this]( Entity entity ) {
            Touch( entity );
            mAgents.erase( entity );
        } );
        world.AddStep( Phase::Physics, [this]( f32 dt ) { Step( dt ); } );
        world.GetServices().Add<NavigationWorld>( *this );
    }

    // ---- snapshots -------------------------------------------------------------

    // What the navmeshes are follows from the level; where the agents were
    // going and which obstacles were in the way does not.
    Ref<const ModuleSnapshot> TrySnapshot() override
    {
        Refresh();
        auto snapshot = CreateRef<NavigationSnapshot>();
        snapshot->mAgents.assign( mAgents.begin(), mAgents.end() );
        snapshot->mObstacles.assign( mObstacles.begin(), mObstacles.end() );
        snapshot->mBuilds = mBuilds;
        return snapshot;
    }

    void Restoring( OptRef<const ModuleSnapshot> snapshotMaybe ) override
    {
        mRestoring = snapshotMaybe ? static_cast<const NavigationSnapshot&>( *snapshotMaybe ) : NavigationSnapshot();
    }

    void Restored() override
    {
        mAgents.clear();
        mObstacles.clear();
        for ( const auto& [entity, run] : mRestoring.mObstacles )
            mObstacles[entity] = run;
        // Every collider looked at again; those that are as they were cost no
        // new tiles.
        mKnown = false;
        Refresh();
        for ( auto& [entity, run] : mRestoring.mAgents )
        {
            // On the navmeshes as they were its way holds; they are numbered
            // anew here.
            run.mBuild = run.mBuild == mRestoring.mBuilds ? mBuilds : 0;
            mAgents[entity] = std::move( run );
        }
        mRestoring = NavigationSnapshot();
    }

    // ---- NavigationWorld ---------------------------------------------------------

    opt<NavPath> TryFindPath( vec3 from, vec3 to ) override
    {
        Refresh();
        const auto meshMaybe = TryMeshAt( from, 0.0f );
        return meshMaybe ? meshMaybe->TryFindPath( from, to ) : nullopt;
    }

    opt<vec3> TryNearest( vec3 point, f32 reach ) override
    {
        Refresh();
        opt<vec3> nearestMaybe;
        for ( const Entity entity : mWorld.GetScene().EntitiesWith<Navmesh>() )
        {
            const auto found = mWalks.find( entity );
            if ( found == mWalks.end() or not found->second.mMesh )
                continue;
            const auto pointMaybe = found->second.mMesh->TryNearest( point, reach, reach );
            if ( pointMaybe and glm::length( *pointMaybe - point ) <= reach and
                 ( not nearestMaybe or glm::length( *pointMaybe - point ) < glm::length( *nearestMaybe - point ) ) )
                nearestMaybe = pointMaybe;
        }
        return nearestMaybe;
    }

    opt<vec3> TryRandomPoint( vec3 centre, f32 radius ) override
    {
        Refresh();
        const auto meshMaybe = TryMeshAt( centre, 0.0f );
        if ( not meshMaybe )
            return nullopt;
        // Thrown at the disc until one lands on ground there is a way to.
        constexpr u32 cThrows = 12;
        for ( u32 thrown = 0; thrown < cThrows; ++thrown )
        {
            Random& random = mWorld.GetRandom();
            const f32 angle = random.Range( 0.0f, 6.2831853f );
            // The square root spreads them evenly over the disc.
            const f32 distance = radius * sqrt( random.Float() );
            const vec3 aim = centre + vec3( cos( angle ), 0.0f, sin( angle ) ) * distance;
            const auto pathMaybe = meshMaybe->TryFindPath( centre, aim );
            if ( pathMaybe and pathMaybe->mWhole and Flat( pathMaybe->mPoints.back() - centre ) <= radius )
                return pathMaybe->mPoints.back();
        }
        return nullopt;
    }

    bool TryGoTo( Entity agent, vec3 target ) override
    {
        const Scene& scene = mWorld.GetScene();
        if ( not scene.Alive( agent ) or not scene.Has<NavAgent>( agent ) )
            return false;
        AgentRun& run = mAgents[agent];
        if ( not run.mTargetMaybe )
        {
            run.Stop();
            run.mSinceSeen = 0;
            mWorld.AtStep( [&] { run.mSeenAt = PositionOf( agent ); } );
        }
        run.mTargetMaybe = target;
        return true;
    }

    bool TryStop( Entity agent ) override
    {
        const Scene& scene = mWorld.GetScene();
        if ( not scene.Alive( agent ) or not scene.Has<NavAgent>( agent ) )
            return false;
        if ( const auto found = mAgents.find( agent ); found != mAgents.end() )
            found->second.Stop();
        return true;
    }

    opt<NavAgentState> TryAgent( Entity agent ) override
    {
        const Scene& scene = mWorld.GetScene();
        if ( not scene.Alive( agent ) or not scene.Has<NavAgent>( agent ) )
            return nullopt;
        NavAgentState state;
        if ( const auto found = mAgents.find( agent ); found != mAgents.end() )
        {
            const AgentRun& run = found->second;
            state.mMoving = run.mTargetMaybe.has_value();
            state.mVelocity = run.mVelocity;
            if ( state.mMoving )
                // Told where and not on its way yet: as the crow flies.
                state.mRemaining = run.mWay.empty() ? Flat( *run.mTargetMaybe - PositionOf( agent ) )
                                                    : run.Remaining( PositionOf( agent ) );
        }
        return state;
    }

    vector<NavEdge> EdgesOf( Entity navmesh ) override
    {
        Refresh();
        const auto found = mWalks.find( navmesh );
        return found == mWalks.end() or not found->second.mMesh ? vector<NavEdge>() : found->second.mMesh->Edges();
    }

    vector<vec3> WayOf( Entity agent ) override
    {
        const auto found = mAgents.find( agent );
        if ( found == mAgents.end() or not found->second.mTargetMaybe or not mWorld.GetScene().Alive( agent ) )
            return {};
        const AgentRun& run = found->second;
        vector<vec3> way{ PositionOf( agent ) };
        way.insert( way.end(), run.mWay.begin() + run.mNext, run.mWay.end() );
        return way;
    }

private:
    // A Navmesh as built: what of, and nothing when that cannot be.
    struct Walk
    {
        WalkSettings mSettings;
        Scope<WalkMesh> mMesh;
    };

    // Who is about in a step, for the others to go round.
    struct Mover
    {
        Entity mEntity;
        vec3 mPosition{ 0.0f };
        vec3 mVelocity{ 0.0f };
        // Where it would go, were it alone.
        vec3 mWanted{ 0.0f };
        f32 mRadius = 0;
    };

    // One who goes round the others: a mover by its index, where it goes, how
    // far it looks, what walls are there, and the velocity it takes.
    struct Avoiding
    {
        size_t mSelf = 0;
        vec3 mTarget{ 0.0f };
        f32 mSight = 0;
        vector<NavEdge> mWalls;
        vec3 mChosen{ 0.0f };
    };

    template <typename T>
    void Watch( initializer_list<Name> fields, const function<void( Entity )>& fn )
    {
        mWorld.OnAdded<T>( fn );
        mWorld.OnRemoved<T>( fn );
        for ( const Name field : fields )
            mWorld.OnChanged<T>( field, fn );
    }

    vec3 PositionOf( Entity entity ) const { return vec3( ComputeWorldMatrix( mWorld.GetScene(), entity )[3] ); }

    // An agent moves its transform, and a collider with no body to move
    // stays where it was.
    void CheckAgent( Entity entity ) const
    {
        const Scene& scene = mWorld.GetScene();
        if ( not scene.Get<NavAgent>( entity ).mMove or scene.Has<CharacterController>( entity ) )
            return;
        const auto bodyMaybe = scene.TryGet<RigidBody>( entity );
        if ( bodyMaybe and not bodyMaybe->mKinematic )
            LogError( "{}: nav_agent: the rigid_body moves it already: make it kinematic, or walk by a "
                      "character_controller",
                      Describe( scene, entity ) );
        else if ( not bodyMaybe and HasCollider( scene, entity ) )
            LogError( "{}: nav_agent: its collider stands still while it walks: add a kinematic rigid_body",
                      Describe( scene, entity ) );
    }

    // ---- what stands still ---------------------------------------------------------

    // Something about the entity changed that may move, make or take away the
    // colliders at it and under it, or a navmesh's box.
    void Touch( Entity entity )
    {
        const Scene& scene = mWorld.GetScene();
        if ( mWalks.contains( entity ) or ( scene.Alive( entity ) and scene.Has<Navmesh>( entity ) ) )
            mNavmeshesTouched = true;
        if ( not mKnown )
            return;
        if ( mSources.contains( entity ) or mWaiting.contains( entity ) or
             ( scene.Alive( entity ) and HasCollider( scene, entity ) ) )
            mTouched.push_back( entity );
        if ( scene.Alive( entity ) )
            for ( const Entity child : ChildrenOf( scene, entity ) )
                Touch( child );
    }

    // The entity's collider where it stands; nothing when it has none, or
    // when it moves.
    opt<ColliderKey> TryStillCollider( Entity entity )
    {
        const Scene& scene = mWorld.GetScene();
        if ( not scene.Alive( entity ) or not HasCollider( scene, entity ) )
            return nullopt;
        Entity owner = Entity::Null;
        // Where it is in its body, down the transforms from it.
        mat4 placement( 1.0f );
        for ( Entity at = entity; scene.Alive( at ); at = ParentOf( scene, at ) )
        {
            // Who walks is no ground, nor is what they carry.
            if ( scene.Has<NavAgent>( at ) or scene.Has<CharacterController>( at ) )
                return nullopt;
            if ( owner != Entity::Null )
                continue;
            if ( scene.Has<RigidBody>( at ) )
                owner = at;
            else if ( const auto transformMaybe = scene.TryGet<Transform>( at ) )
                placement = LocalMatrix( *transformMaybe ) * placement;
        }
        if ( owner == Entity::Null )
            return TryColliderOf( scene, entity, entity, ComputeWorldMatrix( scene, entity ) );
        // The physics gives a body no triangles.
        if ( not scene.Has<NavObstacle>( owner ) or scene.Has<MeshCollider>( entity ) or
             scene.Has<TerrainRuntime>( entity ) )
            return nullopt;
        if ( mWorld.Editing() )
            return TryColliderOf( scene, entity, owner, ComputeWorldMatrix( scene, entity ) );
        const auto found = mObstacles.find( owner );
        if ( found == mObstacles.end() or not found->second.mPlacedMaybe )
            return nullopt;
        return TryColliderOf( scene, entity, owner, *found->second.mPlacedMaybe * placement );
    }

    void MarkDirty( const NavSource& source )
    {
        for ( auto& [entity, walk] : mWalks )
            if ( walk.mMesh )
                walk.mMesh->MarkDirty( source.mMin, source.mMax );
    }

    // The entity's part of the ground as its components say now.
    void Examine( Entity entity )
    {
        const auto keyMaybe = TryStillCollider( entity );
        const auto found = mSources.find( entity );
        if ( keyMaybe and found != mSources.end() and found->second.mSource->mKey == *keyMaybe )
        {
            mWaiting.erase( entity );
            return;
        }
        if ( found != mSources.end() )
            MarkDirty( *found->second.mSource );
        AssetRef<ModelAsset> modelRef;
        if ( keyMaybe and keyMaybe->mModel )
        {
            modelRef = mAssets.Load<ModelAsset>( keyMaybe->mModel );
            if ( modelRef.State() == AssetState::Loading )
            {
                mSources.erase( entity );
                mWaiting[entity] = std::move( modelRef );
                return;
            }
        }
        mWaiting.erase( entity );
        if ( not keyMaybe )
        {
            mSources.erase( entity );
            return;
        }
        // A model that failed is the physics' to tell of: it has no triangles.
        Held held{ .mSource = CreateRef<const NavSource>( SourceOf( *keyMaybe, modelRef.TryGet() ) ),
                   .mModel = std::move( modelRef ) };
        MarkDirty( *held.mSource );
        mSources[entity] = std::move( held );
    }

    void TrackObstacles( f32 dt )
    {
        const Scene& scene = mWorld.GetScene();
        for ( const Entity entity : scene.EntitiesWith<NavObstacle>() )
        {
            const mat4 now = ComputeWorldMatrix( scene, entity );
            const auto [at, added] = mObstacles.try_emplace( entity );
            ObstacleRun& run = at->second;
            // A level starts with its doors where they are.
            if ( added )
            {
                run = ObstacleRun{ .mSeen = now, .mStill = 0, .mPlacedMaybe = now };
                Touch( entity );
                continue;
            }
            if ( not SamePlace( now, run.mSeen ) )
            {
                run.mSeen = now;
                run.mStill = 0;
            }
            else
                run.mStill += dt;
            if ( run.mPlacedMaybe and not SamePlace( now, *run.mPlacedMaybe ) )
            {
                run.mPlacedMaybe.reset();
                Touch( entity );
            }
            else if ( not run.mPlacedMaybe and run.mStill >= scene.Get<NavObstacle>( entity ).mRest )
            {
                run.mPlacedMaybe = now;
                Touch( entity );
            }
        }
    }

    // ---- the navmeshes ---------------------------------------------------------------

    // The navmeshes as the level is now: what is touched looked at again, and
    // the tiles it is on made anew. A script may ask in the middle of a
    // frame: the ground is where the steps have it.
    void Refresh()
    {
        const Scene& scene = mWorld.GetScene();
        if ( mWalks.empty() and scene.EntitiesWith<Navmesh>().empty() )
        {
            // None asks for the ground: it is looked at when one does.
            mKnown = false;
            mSources.clear();
            mWaiting.clear();
            mTouched.clear();
            return;
        }
        for ( const Entity entity : mTerrains.Changed( scene ) )
            Touch( entity );
        for ( const Entity entity : mScatters.Changed( scene ) )
            Touch( entity );
        const bool arrived =
            ranges::any_of( mWaiting, []( const auto& at ) { return at.second.State() != AssetState::Loading; } );
        if ( mKnown and mTouched.empty() and not mNavmeshesTouched and not arrived )
            return;
        mWorld.AtStep( [this] { RefreshNow(); } );
    }

    void RefreshNow()
    {
        const Scene& scene = mWorld.GetScene();
        if ( std::exchange( mNavmeshesTouched, false ) or not mKnown )
            RefreshNavmeshes();

        vector<Entity> touched = std::exchange( mTouched, {} );
        for ( const auto& [entity, modelRef] : mWaiting )
            touched.push_back( entity );
        if ( not std::exchange( mKnown, true ) )
        {
            for ( const auto& [entity, held] : mSources )
                touched.push_back( entity );
            const auto add = [&]( const vector<Entity>& entities ) {
                touched.insert( touched.end(), entities.begin(), entities.end() );
            };
            add( scene.EntitiesWith<BoxCollider>() );
            add( scene.EntitiesWith<SphereCollider>() );
            add( scene.EntitiesWith<CapsuleCollider>() );
            add( scene.EntitiesWith<ConvexCollider>() );
            add( scene.EntitiesWith<MeshCollider>() );
            add( scene.EntitiesWith<TerrainRuntime>() );
            add( scene.EntitiesWith<ScatterRuntime>() );
        }
        hset<Entity> seen;
        for ( const Entity entity : touched )
            if ( seen.insert( entity ).second )
                Examine( entity );

        // In the entities' order, which a snapshot keeps.
        vector<pair<Entity, Ref<const NavSource>>> held;
        for ( const auto& [entity, source] : mSources )
            held.emplace_back( entity, source.mSource );
        ranges::sort( held, {}, []( const auto& at ) { return static_cast<u32>( at.first ); } );
        vector<Ref<const NavSource>> sources;
        for ( auto& [entity, source] : held )
            sources.push_back( std::move( source ) );
        bool built = false;
        for ( auto& [entity, walk] : mWalks )
        {
            // The first time once the level is all in, not once a model.
            if ( not walk.mMesh or ( not walk.mMesh->Built() and not mWaiting.empty() ) )
                continue;
            built = walk.mMesh->Build( sources, mWorld.GetApp().GetJobs() ) or built;
        }
        if ( built )
            ++mBuilds;
    }

    void RefreshNavmeshes()
    {
        const Scene& scene = mWorld.GetScene();
        erase_if( mWalks,
                  [&]( const auto& at ) { return not scene.Alive( at.first ) or not scene.Has<Navmesh>( at.first ); } );
        for ( const Entity entity : scene.EntitiesWith<Navmesh>() )
        {
            const Navmesh& navmesh = scene.Get<Navmesh>( entity );
            const mat4 world = ComputeWorldMatrix( scene, entity );
            const vec3 half = glm::abs( navmesh.mSize ) * 0.5f *
                              vec3( glm::length( vec3( world[0] ) ), glm::length( vec3( world[1] ) ),
                                    glm::length( vec3( world[2] ) ) );
            WalkSettings settings{ .mMin = vec3( world[3] ) - half,
                                   .mMax = vec3( world[3] ) + half,
                                   .mRadius = navmesh.mRadius,
                                   .mHeight = navmesh.mHeight,
                                   .mMaxSlope = navmesh.mMaxSlope,
                                   .mStepHeight = navmesh.mStepHeight,
                                   .mCell = navmesh.mCell,
                                   .mIgnores = navmesh.mIgnores };
            const auto found = mWalks.find( entity );
            if ( found != mWalks.end() and found->second.mSettings == settings )
                continue;
            Walk walk{ .mSettings = settings, .mMesh = {} };
            auto meshMaybe = WalkMesh::TryCreate( std::move( settings ) );
            if ( meshMaybe )
                walk.mMesh = std::move( *meshMaybe );
            else
                LogError( "{}: navmesh: {}", Describe( scene, entity ), meshMaybe.error() );
            mWalks[entity] = std::move( walk );
        }
    }

    // The navmesh one of `radius` goes over at a place: of those there, the
    // one for the least size that is no less than its own, or the largest.
    OptRef<const WalkMesh> TryMeshAt( vec3 position, f32 radius ) const
    {
        OptRef<const WalkMesh> bestMaybe;
        for ( const Entity entity : mWorld.GetScene().EntitiesWith<Navmesh>() )
        {
            const auto found = mWalks.find( entity );
            if ( found == mWalks.end() or not found->second.mMesh or not found->second.mMesh->Built() or
                 not found->second.mMesh->Reaches( position ) )
                continue;
            const WalkMesh& mesh = *found->second.mMesh;
            // The one it is in before one it is beside.
            const bool within = mesh.Contains( position );
            const bool bestWithin = bestMaybe and bestMaybe->Contains( position );
            if ( not bestMaybe or within != bestWithin )
            {
                if ( not bestMaybe or within )
                    bestMaybe = mesh;
                continue;
            }
            const f32 own = mesh.Settings().mRadius;
            const f32 best = bestMaybe->Settings().mRadius;
            const bool fits = own >= radius - 1e-3f;
            const bool bestFits = best >= radius - 1e-3f;
            if ( fits != bestFits ? fits : ( fits ? own < best : own > best ) )
                bestMaybe = mesh;
        }
        return bestMaybe;
    }

    // ---- the agents ------------------------------------------------------------------

    void Step( f32 dt )
    {
        Scene& scene = mWorld.GetScene();
        TrackObstacles( dt );
        Refresh();
        const vector<Entity> agents = scene.EntitiesWith<NavAgent>();
        if ( agents.empty() )
            return;
        BUBBLE_PROFILE_ZONE_NAMED( "Navigation" );
        const auto physicsMaybe = mWorld.GetServices().TryGet<PhysicsWorld>();

        // Everyone's wish from where everyone is, and only then a step for
        // each: who comes first in the scene gains nothing by it.
        vector<Mover>& movers = mMovers;
        movers.clear();
        for ( const Entity entity : agents )
        {
            const NavAgent& agent = scene.Get<NavAgent>( entity );
            AgentRun& run = mAgents[entity];
            const vec3 position = PositionOf( entity );
            movers.push_back( Mover{ .mEntity = entity,
                                     .mPosition = position,
                                     .mVelocity = run.mVelocity,
                                     .mWanted = Lead( entity, agent, run, position, dt ),
                                     .mRadius = agent.mRadius } );
        }
        if ( physicsMaybe )
            for ( const Entity entity : scene.EntitiesWith<CharacterController>() )
            {
                if ( scene.Has<NavAgent>( entity ) )
                    continue;
                const auto characterMaybe = physicsMaybe->TryCharacter( entity );
                const vec3 velocity = characterMaybe ? Level( characterMaybe->mVelocity ) : vec3( 0.0f );
                movers.push_back( Mover{ .mEntity = entity,
                                         .mPosition = PositionOf( entity ),
                                         .mVelocity = velocity,
                                         .mWanted = velocity,
                                         .mRadius = scene.Get<CharacterController>( entity ).mRadius } );
            }

        // Round each other side by side on the pool: each from where all are,
        // writing its own alone. The ground is asked first, here: Detour
        // answers one at a time.
        mRounds.clear();
        for ( size_t at = 0; at < agents.size(); ++at )
        {
            const NavAgent& agent = scene.Get<NavAgent>( agents[at] );
            const AgentRun& run = mAgents[agents[at]];
            if ( not agent.mAvoid or not run.mTargetMaybe )
                continue;
            Avoiding& avoiding = mRounds.emplace_back( Avoiding{ .mSelf = at,
                                                                 .mTarget = *run.mTargetMaybe,
                                                                 .mSight = agent.mRadius * 2.0f + agent.mSpeed * 1.5f,
                                                                 .mWalls = {} } );
            if ( const auto meshMaybe = TryMeshAt( movers[at].mPosition, agent.mRadius ) )
                avoiding.mWalls = meshMaybe->WallsNear( movers[at].mPosition, avoiding.mSight );
        }
        SortAcross( movers );
        mWorld.GetApp().GetJobs().ParallelFor( static_cast<u32>( mRounds.size() ), 16, [&]( u32 begin, u32 end ) {
            dtObstacleAvoidanceQuery query;
            query.init( cMostCircles, cMostWalls );
            for ( u32 at = begin; at < end; ++at )
                mRounds[at].mChosen = Round( movers, mRounds[at], query );
        } );
        // Only now, for each looks at what the others wanted.
        for ( const Avoiding& avoiding : mRounds )
            movers[avoiding.mSelf].mWanted = avoiding.mChosen;

        for ( size_t at = 0; at < agents.size(); ++at )
        {
            const NavAgent& agent = scene.Get<NavAgent>( agents[at] );
            AgentRun& run = mAgents[agents[at]];
            const vec3 change = movers[at].mWanted - run.mVelocity;
            const f32 most = agent.mAcceleration * dt;
            const f32 much = glm::length( change );
            run.mVelocity = much <= most ? movers[at].mWanted : run.mVelocity + change * ( most / much );
            if ( agent.mMove )
                TakeStep( agents[at], agent, run, movers[at].mPosition, dt, physicsMaybe );
        }
    }

    // Finds the agent's way or keeps to the one it has, sees whether it came:
    // the velocity it would go at, were it alone.
    vec3 Lead( Entity entity, const NavAgent& agent, AgentRun& run, vec3 position, f32 dt )
    {
        if ( not run.mTargetMaybe )
            return vec3( 0.0f );
        run.mSincePlanned += dt;
        const auto meshMaybe = TryMeshAt( position, agent.mRadius );
        // The level's models are still coming in.
        if ( not meshMaybe and not mWaiting.empty() )
            return vec3( 0.0f );
        // Pushed or carried off every navmesh it has no way, whatever way it
        // had.
        if ( not meshMaybe or NeedsWay( run, position ) )
        {
            const auto pathMaybe = meshMaybe ? meshMaybe->TryFindPath( position, *run.mTargetMaybe ) : nullopt;
            if ( pathMaybe )
            {
                run.mWay = pathMaybe->mPoints;
                run.mNext = 1;
                run.mWhole = pathMaybe->mWhole;
                run.mPlannedTo = *run.mTargetMaybe;
                run.mSincePlanned = 0;
                run.mBuild = mBuilds;
                run.mLost = 0;
            }
            else if ( meshMaybe and meshMaybe->TryMove( position, position ) )
            {
                // It stands on the ground, and its target does not.
                Arrive( entity, run, false );
                return vec3( 0.0f );
            }
            else
            {
                run.mWay.clear();
                run.mBuild = 0;
                run.mLost += dt;
                if ( run.mLost >= cLostAfter )
                {
                    LogWarning( "{}: nav_agent: on no navmesh, there is no way from here",
                                Describe( mWorld.GetScene(), entity ) );
                    Arrive( entity, run, false );
                }
                return vec3( 0.0f );
            }
        }

        // On to the next corner at this one, or as soon as it is in sight.
        while ( run.mNext + 1 < run.mWay.size() and ( Flat( run.mWay[run.mNext] - position ) < cCornerReach or
                                                      meshMaybe->Clear( position, run.mWay[run.mNext + 1], 0.0f ) ) )
            ++run.mNext;
        const f32 remaining = run.Remaining( position );
        if ( remaining <= max( agent.mStopDistance, 0.01f ) )
        {
            Arrive( entity, run, run.mWhole );
            return vec3( 0.0f );
        }
        if ( agent.mMove and Stuck( agent, run, position, dt ) )
        {
            // Held up beside its target, by others who came first, it is there.
            const bool near = run.mWhole and remaining <= agent.mStopDistance + agent.mRadius * 8.0f;
            if ( near or run.mStuck >= cStuckAfter )
            {
                Arrive( entity, run, near );
                return vec3( 0.0f );
            }
            run.mBuild = 0;
        }
        const vec3 way = Level( run.mWay[run.mNext] - position );
        const f32 length = glm::length( way );
        if ( length <= 0.0f )
            return vec3( 0.0f );
        // As fast as it can still brake from.
        const f32 brake =
            sqrt( 2.0f * max( agent.mAcceleration, 0.0f ) * max( remaining - agent.mStopDistance + 0.02f, 0.0f ) );
        return way * ( min( agent.mSpeed, brake ) / length );
    }

    // Whether to look for its way: it has none, the ground changed, the
    // target moved, or something pushed it off.
    bool NeedsWay( const AgentRun& run, vec3 position ) const
    {
        if ( run.mWay.empty() or run.mBuild != mBuilds )
            return true;
        const f32 moved = glm::length( *run.mTargetMaybe - run.mPlannedTo );
        // A target far off may move a little; none is behind for long.
        if ( moved > max( 0.1f, run.Remaining( position ) * 0.1f ) )
            return true;
        if ( run.mSincePlanned < cPathEvery )
            return false;
        if ( moved > 0.05f )
            return true;
        const auto meshMaybe = TryMeshAt( position, 0.0f );
        return meshMaybe and not meshMaybe->Clear( position, run.mWay[run.mNext], 0.5f );
    }

    // Looked at once a second: whether it got a quarter of the way it could
    // have.
    static bool Stuck( const NavAgent& agent, AgentRun& run, vec3 position, f32 dt )
    {
        run.mSinceSeen += dt;
        if ( run.mSinceSeen < 1.0f )
            return false;
        const f32 moved = Flat( position - run.mSeenAt );
        const bool stuck = agent.mSpeed > 0.01f and moved < agent.mSpeed * run.mSinceSeen * 0.25f;
        run.mSinceSeen = 0;
        run.mSeenAt = position;
        run.mStuck = stuck ? run.mStuck + 1 : 0;
        return stuck;
    }

    void Arrive( Entity entity, AgentRun& run, bool reached )
    {
        run.Stop();
        mWorld.GetEvents().Emit( ScriptCall{ entity, "on_arrive"_n, { reached } } );
    }

    void SortAcross( const vector<Mover>& movers )
    {
        mAcross.clear();
        mWidest = 0;
        for ( size_t at = 0; at < movers.size(); ++at )
        {
            mAcross.emplace_back( movers[at].mPosition.x, at );
            mWidest = max( mWidest, movers[at].mRadius );
        }
        ranges::sort( mAcross );
    }

    // The velocity nearest the one it wants that runs into nobody soon, nor
    // off the ground.
    vec3 Round( const vector<Mover>& movers, const Avoiding& avoiding, dtObstacleAvoidanceQuery& query ) const
    {
        const Mover& own = movers[avoiding.mSelf];
        const f32 sight = avoiding.mSight;
        // Those as far along X as it sees, and no others.
        const f32 aside = sight + own.mRadius + mWidest;
        const auto first = ranges::lower_bound( mAcross, own.mPosition.x - aside, {}, &pair<f32, size_t>::first );
        const auto last = ranges::upper_bound( mAcross, own.mPosition.x + aside, {}, &pair<f32, size_t>::first );
        vector<pair<f32, size_t>> near;
        for ( const auto& [across, at] : ranges::subrange( first, last ) )
        {
            const Mover& other = movers[at];
            const vec3 apart = other.mPosition - own.mPosition;
            const f32 reach = own.mRadius + other.mRadius;
            if ( at == avoiding.mSelf or abs( apart.y ) > 2.0f or Flat( apart ) > sight + reach )
                continue;
            // Whoever stands where it goes is who it goes to.
            if ( Flat( other.mPosition - avoiding.mTarget ) < reach )
                continue;
            near.emplace_back( Flat( apart ), at );
        }
        if ( near.empty() )
            return own.mWanted;
        ranges::sort( near );
        near.resize( min( near.size(), static_cast<size_t>( cMostCircles ) ) );
        query.reset();
        for ( const auto& [distance, at] : near )
        {
            const Mover& other = movers[at];
            query.addCircle( &other.mPosition.x, other.mRadius, &other.mVelocity.x, &other.mWanted.x );
        }
        const span<const NavEdge> walls( avoiding.mWalls );
        for ( const NavEdge& wall : walls.first( min( walls.size(), static_cast<size_t>( cMostWalls ) ) ) )
            query.addSegment( &wall.mFrom.x, &wall.mTo.x );
        // Detour's crowd's own, but for looking less far ahead: a man, not a
        // tanker.
        constexpr dtObstacleAvoidanceParams cParams{ .velBias = 0.4f,
                                                     .weightDesVel = 2.0f,
                                                     .weightCurVel = 0.75f,
                                                     .weightSide = 0.75f,
                                                     .weightToi = 2.5f,
                                                     .horizTime = 1.5f,
                                                     .gridSize = 33,
                                                     .adaptiveDivs = 7,
                                                     .adaptiveRings = 2,
                                                     .adaptiveDepth = 5 };
        vec3 chosen( 0.0f );
        query.sampleVelocityAdaptive( &own.mPosition.x, own.mRadius, glm::length( own.mWanted ), &own.mVelocity.x,
                                      &own.mWanted.x, &chosen.x, &cParams );
        // Those already in each other part.
        for ( const auto& [distance, at] : near )
        {
            const f32 inside = own.mRadius + movers[at].mRadius - distance;
            if ( inside > 0.0f and distance > 1e-3f )
                chosen -= Level( movers[at].mPosition - own.mPosition ) * ( inside * 4.0f / distance );
        }
        return Level( chosen );
    }

    // The step itself: a character's velocity, or the transform.
    void TakeStep( Entity entity,
                   const NavAgent& agent,
                   const AgentRun& run,
                   vec3 position,
                   f32 dt,
                   OptRef<PhysicsWorld> physicsMaybe )
    {
        Scene& scene = mWorld.GetScene();
        const auto transformMaybe = scene.TryGet<Transform>( entity );
        if ( not transformMaybe )
            return;
        if ( scene.Has<CharacterController>( entity ) )
        {
            const auto characterMaybe = physicsMaybe ? physicsMaybe->TryCharacter( entity ) : nullopt;
            if ( characterMaybe )
            {
                const f32 fall =
                    characterMaybe->mOnGround ? 0.0f : characterMaybe->mVelocity.y + physicsMaybe->Gravity().y * dt;
                (void)physicsMaybe->TrySetCharacterVelocity( entity, run.mVelocity + vec3( 0.0f, fall, 0.0f ) +
                                                                         characterMaybe->mGroundVelocity );
            }
        }
        else if ( const f32 speed = glm::length( run.mVelocity ); speed > 0.0f )
        {
            vec3 to = position + run.mVelocity * dt;
            if ( const auto meshMaybe = TryMeshAt( position, agent.mRadius ) )
                if ( const auto movedMaybe = meshMaybe->TryMove( position, to ) )
                {
                    // One a little off the ground's edge comes back to it at
                    // a walk, not in a leap.
                    const vec3 way = Level( *movedMaybe - position );
                    const f32 length = glm::length( way );
                    const f32 most = speed * dt * 1.5f;
                    to = position + ( length > most ? way * ( most / length ) : way );
                    to.y = HeightAt( vec3( to.x, movedMaybe->y, to.z ), meshMaybe->Settings(), physicsMaybe );
                }
            const mat4 toLocal = glm::inverse( ParentMatrix( entity ) );
            transformMaybe->mPosition = vec3( toLocal * vec4( to, 1.0f ) );
        }
        Turn( entity, *transformMaybe, agent, run.mVelocity, dt );
    }

    // The ground's height: the navmesh's is a square's too high or low, so a
    // ray asks the level itself where there is physics.
    f32 HeightAt( vec3 place, const WalkSettings& settings, OptRef<PhysicsWorld> physicsMaybe ) const
    {
        if ( not physicsMaybe )
            return place.y;
        const f32 reach = settings.mStepHeight + settings.mCell;
        const auto hitMaybe =
            physicsMaybe->TryRaycast( place + vec3( 0.0f, reach, 0.0f ), place - vec3( 0.0f, reach, 0.0f ) );
        return hitMaybe and mSources.contains( hitMaybe->mEntity ) ? hitMaybe->mPoint.y : place.y;
    }

    // Its -Z toward where it goes, upright.
    void Turn( Entity entity, Transform& transform, const NavAgent& agent, vec3 velocity, f32 dt ) const
    {
        if ( agent.mTurnSpeed <= 0.0f or glm::length( velocity ) < 0.2f )
            return;
        const vec3 forward = -vec3( ComputeWorldMatrix( mWorld.GetScene(), entity )[2] );
        const f32 now = atan2( -forward.x, -forward.z );
        const f32 wanted = atan2( -velocity.x, -velocity.z );
        constexpr f32 cTurn = 6.2831853f;
        f32 change = wanted - now;
        change -= cTurn * round( change / cTurn );
        const f32 most = agent.mTurnSpeed * dt;
        const f32 yaw = now + clamp( change, -most, most );
        const quat turned = glm::angleAxis( yaw, vec3( 0.0f, 1.0f, 0.0f ) );
        mat3 parent( ParentMatrix( entity ) );
        for ( int axis = 0; axis < 3; ++axis )
            parent[axis] = glm::normalize( parent[axis] );
        transform.mRotation = AnglesOf( glm::normalize( glm::inverse( glm::quat_cast( parent ) ) * turned ) );
    }

    mat4 ParentMatrix( Entity entity ) const
    {
        const Scene& scene = mWorld.GetScene();
        const Entity parent = ParentOf( scene, entity );
        return parent == Entity::Null ? mat4( 1.0f ) : ComputeWorldMatrix( scene, parent );
    }

    // A collider in the ground, its model kept in while it is.
    struct Held
    {
        Ref<const NavSource> mSource;
        AssetRef<ModelAsset> mModel;
    };

    World& mWorld;
    AssetRegistry& mAssets;
    hmap<Entity, Walk> mWalks;
    bool mNavmeshesTouched = true;
    // Counts the builds that changed something, from 1.
    u64 mBuilds = 0;
    // Whether mSources is what the level has, but for mTouched.
    bool mKnown = false;
    hmap<Entity, Held> mSources;
    // Colliders whose models load.
    hmap<Entity, AssetRef<ModelAsset>> mWaiting;
    TerrainWatch mTerrains;
    ScatterWatch mScatters;
    vector<Entity> mTouched;
    hmap<Entity, ObstacleRun> mObstacles;
    hmap<Entity, AgentRun> mAgents;
    // A step's own, kept for their room: who moves, along X, the widest of
    // them, and those who look for a way round the others.
    vector<Mover> mMovers;
    vector<pair<f32, size_t>> mAcross;
    f32 mWidest = 0;
    vector<Avoiding> mRounds;
    NavigationSnapshot mRestoring;
};

NavigationWorld& NavigationOf( World& world )
{
    return world.Get<NavigationWorld>();
}

void ScriptsOfNavigation( ScriptApi& api )
{
    api.ExtendComponent(
        Name::Declare( "nav_agent" ),
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            const auto state = [&world]( Entity entity ) {
                return NavigationOf( world ).TryAgent( entity ).value_or( NavAgentState{} );
            };
            type.Method( "go_to",
                         [&world]( ScriptComponent& self, vec3 target ) {
                             if ( not isfinite( target.x ) or not isfinite( target.y ) or not isfinite( target.z ) )
                                 throw LuaError(
                                     "nav_agent:go_to: the target is no place: a number in it is not finite" );
                             (void)NavigationOf( world ).TryGoTo( self.mEntity, target );
                         } )
                .Method( "stop",
                         [&world]( ScriptComponent& self ) { (void)NavigationOf( world ).TryStop( self.mEntity ); } )
                .Property( "moving", [state]( ScriptComponent& self ) { return state( self.mEntity ).mMoving; } )
                .Property( "remaining", [state]( ScriptComponent& self ) { return state( self.mEntity ).mRemaining; } )
                .Property( "velocity", [state]( ScriptComponent& self ) { return state( self.mEntity ).mVelocity; } );
        },
        "    moving: boolean\n"
        "    remaining: number\n"
        "    velocity: vector\n"
        "    function go_to(self, target: vector): ()\n"
        "    function stop(self): ()\n" );

    api.AddGlobals(
        []( LuaState& lua, World& world ) {
            LuaTable navigation = lua.NewTable();
            navigation["find_path"] = [&lua, &world]( vec3 from, vec3 to ) {
                const auto pathMaybe = NavigationOf( world ).TryFindPath( from, to );
                if ( not pathMaybe or not pathMaybe->mWhole )
                    return LuaValue();
                LuaTable points = lua.NewTable();
                for ( const vec3 point : pathMaybe->mPoints )
                    points.Append( lua.Value( point ) );
                return LuaValue( points );
            };
            navigation["nearest"] = [&world]( vec3 point, opt<f32> reachMaybe ) {
                return NavigationOf( world ).TryNearest( point, reachMaybe.value_or( 5.0f ) );
            };
            navigation["random_point"] = [&world]( vec3 centre, f32 radius ) {
                return NavigationOf( world ).TryRandomPoint( centre, radius );
            };
            lua.Globals()["navigation"] = navigation;
        },
        "declare navigation: {\n"
        "    find_path: (from: vector, to: vector) -> { vector }?,\n"
        "    nearest: (point: vector, reach: number?) -> vector?,\n"
        "    random_point: (centre: vector, radius: number) -> vector?,\n"
        "}\n" );

    api.AddCallback( "on_arrive", "on_arrive( self, reached: boolean )" );
}
}

ModuleType NavigationModule( AssetRegistry& assets )
{
    return ModuleType{
        .mName = "navigation",
        .mDescribe =
            []( Reflection& reflection, ComponentTypes& componentTypes ) {
                reflection.Type<Navmesh>( "navmesh" )
                    .Note( "A box where characters find their way: the ground in it is found from the colliders that "
                           "stand still. Select it to see it" )
                    .Field<&Navmesh::mSize>( "size",
                                             { .mTooltip = "The box in meters, about the entity, times its "
                                                           "scale; along the world's axes however it is turned" } )
                    .Field<&Navmesh::mRadius>(
                        "radius", { .mTooltip = "Of whom it is for, in meters: how far from walls they keep" } )
                    .Field<&Navmesh::mHeight>(
                        "height", { .mTooltip = "Of whom it is for, in meters: the lowest ceiling they go under" } )
                    .Field<&Navmesh::mMaxSlope>( "max_slope", { .mMin = 0,
                                                                .mMax = 89,
                                                                .mFlags = FieldInfo::Angle | FieldInfo::Slider,
                                                                .mTooltip = "The steepest ground they climb" } )
                    .Field<&Navmesh::mStepHeight>( "step_height",
                                                   { .mTooltip = "The highest step they climb, in meters" } )
                    .Field<&Navmesh::mCell>(
                        "cell", { .mTooltip = "The side of the squares the ground is looked over by, in meters. "
                                              "Smaller finds narrower ways and takes longer; half the radius does" } )
                    .Field<&Navmesh::mIgnores>(
                        "ignores", { .mTooltip = "Layers whose colliders are not there for it: collision.layer" } );
                reflection.Type<NavAgent>( "nav_agent" )
                    .Note( "Goes where a script tells it - nav_agent:go_to( point ) - over a navmesh, round walls and "
                           "others. Walks by the entity's character_controller if it has one, else moves the entity" )
                    .Field<&NavAgent::mSpeed>( "speed", { .mTooltip = "Meters a second" } )
                    .Field<&NavAgent::mAcceleration>(
                        "acceleration", { .mTooltip = "Meters a second, each second: how soon it is at its speed" } )
                    .Field<&NavAgent::mTurnSpeed>(
                        "turn_speed",
                        { .mMin = 0,
                          .mMax = 3600,
                          .mFlags = FieldInfo::Angle,
                          .mTooltip = "Degrees a second it turns the way it goes, radians in scripts; 0 does not" } )
                    .Field<&NavAgent::mRadius>( "radius",
                                                { .mTooltip = "Its own size, in meters: how far others go round it" } )
                    .Field<&NavAgent::mStopDistance>(
                        "stop_distance", { .mTooltip = "How far from its target it has arrived, in meters" } )
                    .Field<&NavAgent::mAvoid>( "avoid", { .mTooltip = "Goes round other agents and characters" } )
                    .Field<&NavAgent::mMove>(
                        "move", { .mTooltip = "Off, it only says where to: a script moves it by nav_agent.velocity" } );
                reflection.Type<NavObstacle>( "nav_obstacle" )
                    .Note( "On a rigid_body: agents go round it while it lies still - a door, a crate - and through "
                           "where it was once it is gone" )
                    .Field<&NavObstacle::mRest>( "rest",
                                                 { .mTooltip = "Seconds it lies still before it is in the way" } );
                componentTypes.Add<Navmesh>( "navigation" );
                componentTypes.Add<NavAgent>( "navigation" );
                componentTypes.Add<NavObstacle>( "navigation" );
            },
        .mCreate = [&assets]( World& world ) -> Scope<Module> { return CreateScope<Navigation>( world, assets ); },
        .mScripts = &ScriptsOfNavigation,
        .mInEditor = true,
    };
}
}
