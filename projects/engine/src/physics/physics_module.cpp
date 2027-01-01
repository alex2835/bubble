#include "bubble/assets/asset_registry.hpp"
#include "bubble/assets/model_asset.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/physics/physics.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/render/scatter.hpp"
#include "bubble/render/terrain.hpp"
#include "bubble/render/water.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scripts/script_api.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/thread.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"
#include "jolt.hpp"
#include "physics_jobs.hpp"
#include "physics_joints.hpp"
#include "physics_ragdoll.hpp"
#include "physics_vehicle.hpp"
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/JobSystemSingleThreaded.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollideShape.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/CollisionDispatch.h>
#include <Jolt/Physics/Collision/GroupFilter.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/ConvexHullShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/HeightFieldShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/Physics/Collision/Shape/OffsetCenterOfMassShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/Shape/SphereShape.h>
#include <Jolt/Physics/Collision/Shape/StaticCompoundShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/StateRecorderImpl.h>
#include <Jolt/RegisterTypes.h>
#include <cstdarg>
#include <cstdio>

namespace bubble
{
namespace physics
{
Pose PoseOf( const mat4& matrix )
{
    Pose pose;
    pose.mPosition = vec3( matrix[3] );
    mat3 axes( matrix );
    for ( int axis = 0; axis < 3; ++axis )
    {
        pose.mScale[axis] = glm::length( axes[axis] );
        if ( pose.mScale[axis] > 0.0f )
            axes[axis] /= pose.mScale[axis];
    }
    pose.mRotation = glm::normalize( glm::quat_cast( axes ) );
    return pose;
}
}

namespace
{
using namespace physics;

// ---- Jolt, once a process ---------------------------------------------------

void JoltTrace( const char* format, ... )
{
    char text[512];
    va_list args;
    va_start( args, format );
    std::vsnprintf( text, sizeof( text ), format, args );
    va_end( args );
    LogInfo( "Jolt: {}", text );
}

#ifdef JPH_ENABLE_ASSERTS
bool JoltAssertFailed( const char* expression, const char* message, const char* file, JPH::uint line )
{
    LogError( "Jolt: {} {} ({}:{})", expression, message ? message : "", file, line );
    // Logged and gone on from: the test or the game says what came of it.
    return false;
}
#endif

// Jolt's factory and type registry are its own globals, made once and kept
// for the process.
void StartJolt()
{
    static const bool cStarted = [] {
        JPH::RegisterDefaultAllocator();
        JPH::Trace = &JoltTrace;
        JPH_IF_ENABLE_ASSERTS( JPH::AssertFailed = &JoltAssertFailed; )
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
        return true;
    }();
    (void)cStarted;
}

// A member that starts Jolt before the members that need it are made.
struct JoltStarted
{
    JoltStarted() { StartJolt(); }
};

// ---- layers: what meets what ------------------------------------------------

// Jolt's layer of a body says what kind it is, in its low bits, and who it
// meets: which of CollisionGroups it is of, in the rest.
enum class LayerKind : u8
{
    // What stands still meets only what moves.
    Static = 0,
    Moving = 1,
    // Meets nothing: who is in it is asked each step.
    Trigger = 2,
};

LayerKind KindOf( JPH::ObjectLayer layer )
{
    return static_cast<LayerKind>( layer & 3 );
}

// The layers and what they ignore, as the world's collision components have
// put them together so far: few, found again by their number.
class CollisionGroups
{
public:
    JPH::ObjectLayer LayerOf( const Collision& collision, LayerKind kind )
    {
        size_t at = 0;
        while ( at < mGroups.size() and
                ( mGroups[at].mLayer != collision.mLayer or mGroups[at].mIgnores != collision.mIgnores ) )
            ++at;
        if ( at == mGroups.size() )
            mGroups.push_back( Group{ collision.mLayer, collision.mIgnores } );
        return static_cast<JPH::ObjectLayer>( ( at << 2 ) | static_cast<size_t>( kind ) );
    }

    bool Meet( JPH::ObjectLayer a, JPH::ObjectLayer b ) const
    {
        const Group& first = mGroups[a >> 2];
        const Group& second = mGroups[b >> 2];
        return not ranges::contains( first.mIgnores, second.mLayer ) and
               not ranges::contains( second.mIgnores, first.mLayer );
    }

    Name NameOf( JPH::ObjectLayer layer ) const { return mGroups[layer >> 2].mLayer; }

private:
    struct Group
    {
        Name mLayer;
        vector<Name> mIgnores;
    };
    vector<Group> mGroups;
};

const JPH::BroadPhaseLayer cStaticBroad( 0 );
const JPH::BroadPhaseLayer cMovingBroad( 1 );

class BroadPhaseLayers final : public JPH::BroadPhaseLayerInterface
{
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return 2; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer( JPH::ObjectLayer layer ) const override
    {
        return KindOf( layer ) == LayerKind::Static ? cStaticBroad : cMovingBroad;
    }
#if defined( JPH_EXTERNAL_PROFILE ) || defined( JPH_PROFILE_ENABLED )
    const char* GetBroadPhaseLayerName( JPH::BroadPhaseLayer layer ) const override
    {
        return layer == cStaticBroad ? "static" : "moving";
    }
#endif
};

class LayerVsBroadPhase final : public JPH::ObjectVsBroadPhaseLayerFilter
{
public:
    bool ShouldCollide( JPH::ObjectLayer layer, JPH::BroadPhaseLayer broad ) const override
    {
        return KindOf( layer ) == LayerKind::Moving or
               ( KindOf( layer ) == LayerKind::Static and broad == cMovingBroad );
    }
};

class LayerPairs final : public JPH::ObjectLayerPairFilter
{
public:
    explicit LayerPairs( const CollisionGroups& groups ) : mGroups( groups ) {}

    bool ShouldCollide( JPH::ObjectLayer a, JPH::ObjectLayer b ) const override
    {
        if ( KindOf( a ) == LayerKind::Trigger or KindOf( b ) == LayerKind::Trigger )
            return false;
        return ( KindOf( a ) == LayerKind::Moving or KindOf( b ) == LayerKind::Moving ) and mGroups.Meet( a, b );
    }

private:
    const CollisionGroups& mGroups;
};

// What a query of the world finds: bodies that are no triggers, but for
// those on the layers it is told to miss.
class QueryLayers final : public JPH::ObjectLayerFilter
{
public:
    QueryLayers( const CollisionGroups& groups, span<const Name> ignores ) : mGroups( groups ), mIgnores( ignores ) {}

    bool ShouldCollide( JPH::ObjectLayer layer ) const override
    {
        return KindOf( layer ) != LayerKind::Trigger and
               ( mIgnores.empty() or not ranges::contains( mIgnores, mGroups.NameOf( layer ) ) );
    }

private:
    const CollisionGroups& mGroups;
    span<const Name> mIgnores;
};

// What a trigger finds: what moves and does not pass it by.
class TriggerLayers final : public JPH::ObjectLayerFilter
{
public:
    TriggerLayers( const CollisionGroups& groups, JPH::ObjectLayer trigger ) : mGroups( groups ), mTrigger( trigger ) {}

    bool ShouldCollide( JPH::ObjectLayer layer ) const override
    {
        return KindOf( layer ) == LayerKind::Moving and mGroups.Meet( layer, mTrigger );
    }

private:
    const CollisionGroups& mGroups;
    JPH::ObjectLayer mTrigger;
};

// Snapshots keep what moves: what stands still is made again as it was.
class MovingOnly final : public JPH::StateRecorderFilter
{
public:
    bool ShouldSaveBody( const JPH::Body& body ) const override { return not body.IsStatic(); }
};

// How large the entity is in the world: its scale and its ancestors', as
// they are written. A matrix's axes would give it with rounding - 0.9999999
// for a turned unit box - and a body made again would not be the body it
// was.
vec3 WorldScale( const Scene& scene, Entity entity )
{
    vec3 scale( 1.0f );
    for ( Entity at = entity; scene.Alive( at ); at = ParentOf( scene, at ) )
        if ( const auto transformMaybe = scene.TryGet<Transform>( at ) )
            scale *= transformMaybe->mScale;
    return scale;
}

// The parent's world matrix: what a body's world pose is local to.
mat4 ParentMatrix( const Scene& scene, Entity entity )
{
    const Entity parent = ParentOf( scene, entity );
    return parent == Entity::Null ? mat4( 1.0f ) : ComputeWorldMatrix( scene, parent );
}

// Whether a scatter has what nobody walks through.
bool HasTrunks( const Scene& scene, Entity entity )
{
    const auto scatterMaybe = scene.TryGet<ScatterRuntime>( entity );
    return scatterMaybe and not scatterMaybe->mLayout->mTrunks.empty();
}

bool HasCollider( const Scene& scene, Entity entity )
{
    return scene.Has<BoxCollider>( entity ) or scene.Has<SphereCollider>( entity ) or
           scene.Has<CapsuleCollider>( entity ) or scene.Has<ConvexCollider>( entity ) or
           scene.Has<MeshCollider>( entity ) or TryTerrain( scene, entity ) or HasTrunks( scene, entity );
}

// The entity whose body a collider belongs to: the nearest with a
// rigid_body, itself or up the tree; with none above, itself.
Entity BodyOwnerOf( const Scene& scene, Entity entity )
{
    for ( Entity at = entity; scene.Alive( at ); at = ParentOf( scene, at ) )
        if ( scene.Has<RigidBody>( at ) )
            return at;
    return entity;
}

// The colliders under `entity` that are parts of its body: down to the next
// rigid_body, whose own they are.
void CollectParts( const Scene& scene, Entity entity, vector<Entity>& parts )
{
    for ( const Entity child : ChildrenOf( scene, entity ) )
    {
        if ( scene.Has<RigidBody>( child ) )
            continue;
        if ( HasCollider( scene, child ) )
            parts.push_back( child );
        CollectParts( scene, child, parts );
    }
}

// Where `part` is in `owner`'s body, which is unscaled: the transforms on
// the way down from it, under the owner's scale. Worked out from the
// transforms as written and not from the owner's pose, so a body made again
// from the same data - a snapshot's - is made the same to the last bit.
mat4 PlacementIn( const Scene& scene, Entity owner, Entity part )
{
    mat4 placement( 1.0f );
    for ( Entity at = part; at != owner and scene.Alive( at ); at = ParentOf( scene, at ) )
        if ( const auto transformMaybe = scene.TryGet<Transform>( at ) )
            placement = LocalMatrix( *transformMaybe ) * placement;
    return glm::scale( mat4( 1.0f ), WorldScale( scene, owner ) ) * placement;
}

Collision CollisionOf( const Scene& scene, Entity entity )
{
    const auto collisionMaybe = scene.TryGet<Collision>( entity );
    return collisionMaybe ? *collisionMaybe : Collision{};
}

// True while it lives.
struct ScopedFlag
{
    explicit ScopedFlag( bool& flag ) : mFlag( flag ) { mFlag = true; }
    ~ScopedFlag() { mFlag = false; }
    ScopedFlag( const ScopedFlag& ) = delete;
    ScopedFlag& operator=( const ScopedFlag& ) = delete;

    bool& mFlag;
};

// A contact as Jolt reports it, gathered during the step for the scripts
// after it.
struct Contact
{
    JPH::uint64 mFirst = 0;
    JPH::uint64 mSecond = 0;
    vec3 mPoint{ 0.0f };
    // From the first towards the second.
    vec3 mNormal{ 0.0f };
    // Which part of each.
    JPH::uint32 mFirstPart = 0;
    JPH::uint32 mSecondPart = 0;
};

class ContactLog final : public JPH::ContactListener
{
public:
    void OnContactAdded( const JPH::Body& first,
                         const JPH::Body& second,
                         const JPH::ContactManifold& manifold,
                         JPH::ContactSettings& ) override
    {
        if ( manifold.mRelativeContactPointsOn1.empty() )
            return;
        const lock_guard lock( mMutex );
        mAdded.push_back( Contact{ first.GetUserData(), second.GetUserData(),
                                   FromJolt( JPH::Vec3( manifold.GetWorldSpaceContactPointOn1( 0 ) ) ),
                                   FromJolt( manifold.mWorldSpaceNormal ), manifold.mSubShapeID1.GetValue(),
                                   manifold.mSubShapeID2.GetValue() } );
    }

    // By whose they are: which thread found one first is chance.
    vector<Contact> Take()
    {
        const lock_guard lock( mMutex );
        ranges::stable_sort( mAdded, {}, []( const Contact& contact ) {
            return tuple( contact.mFirst, contact.mSecond, contact.mFirstPart, contact.mSecondPart );
        } );
        return std::exchange( mAdded, {} );
    }

private:
    mutex mMutex;
    vector<Contact> mAdded;
};

// The pairs of bodies a joint keeps from colliding. A body's group is its
// entity, its subgroup 0.
class JointedPairs final : public JPH::GroupFilter
{
public:
    bool CanCollide( const JPH::CollisionGroup& first, const JPH::CollisionGroup& second ) const override
    {
        const auto found = mApart.find( Key( first ) );
        return found == mApart.end() or ranges::find( found->second, Key( second ) ) == found->second.end();
    }

    // A body by its entity, and the bone of a ragdoll from 1.
    static u64 KeyOf( Entity entity, u32 bone = 0 ) { return ( UserDataOf( entity ) << 32 ) | bone; }

    void Keep( u64 first, u64 second, bool apart )
    {
        Set( first, second, apart );
        Set( second, first, apart );
    }

    void Clear() { mApart.clear(); }

private:
    static u64 Key( const JPH::CollisionGroup& group )
    {
        return ( static_cast<u64>( group.GetGroupID() ) << 32 ) | group.GetSubGroupID();
    }

    // Each pair once a joint: two joints between the same bodies count twice.
    void Set( u64 from, u64 key, bool apart )
    {
        vector<u64>& others = mApart[from];
        if ( apart )
            others.push_back( key );
        else if ( const auto found = ranges::find( others, key ); found != others.end() )
            others.erase( found );
    }

    hmap<u64, vector<u64>> mApart;
};

// What a constraint in Jolt is of: its entity, and which of the entity's -
// its joint, its vehicle. Jolt's user data on the constraint.
enum class Slot : u32
{
    Joint = 0,
    Vehicle = 1,
    // A ragdoll, and its bones' joints after: 2 + the bone.
    Ragdoll = 2,
};

u64 KeyOf( Entity entity, Slot slot )
{
    return UserDataOf( entity ) | ( static_cast<u64>( slot ) << 32 );
}

Slot SlotOf( u64 key )
{
    return static_cast<Slot>( key >> 32 );
}

// A constraint as a snapshot keeps it, in the order Jolt holds them - the
// order it restores them by -; a joint with its frame on the connected body
// as it was when the joint was made.
struct KeptJoint
{
    u64 mKey = 0;
    JointFrame mConnectedFrame;
};

// The bodies' state as a snapshot keeps it: Jolt's own bytes, which entity
// had which body, to make them again under their ids, and the joints in the
// order Jolt holds them.
class PhysicsSnapshot final : public ModuleSnapshot
{
public:
    PhysicsSnapshot( string state,
                     vector<pair<Entity, JPH::uint32>> bodies,
                     vector<KeptJoint> joints,
                     vector<pair<u64, JPH::uint32>> bones,
                     hmap<Entity, vector<Entity>> inside )
        : mState( std::move( state ) ),
          mBodies( std::move( bodies ) ),
          mJoints( std::move( joints ) ),
          mBones( std::move( bones ) ),
          mInside( std::move( inside ) )
    {
    }

    const string& State() const { return mState; }
    const vector<pair<Entity, JPH::uint32>>& Bodies() const { return mBodies; }
    const vector<KeptJoint>& Joints() const { return mJoints; }
    // A ragdoll's bones' bodies, by JointedPairs::KeyOf.
    const vector<pair<u64, JPH::uint32>>& Bones() const { return mBones; }
    // Who was in each trigger: they do not enter it again.
    const hmap<Entity, vector<Entity>>& Inside() const { return mInside; }

private:
    string mState;
    vector<pair<Entity, JPH::uint32>> mBodies;
    vector<KeptJoint> mJoints;
    vector<pair<u64, JPH::uint32>> mBones;
    hmap<Entity, vector<Entity>> mInside;
};

// An active ragdoll's bodies and joints, bone by bone; none while it is off
// or its model loads.
struct RagdollState
{
    AssetRef<ModelAsset> mModel;
    RagdollSkeleton mSkeleton;
    vector<JPH::BodyID> mBodies;
    // Where the bodies were as the last step began: frames ease them from it.
    vector<Pose> mBefore;
    vector<JPH::Ref<JPH::TwoBodyConstraint>> mJoints;
    // From the model's units to metres.
    f32 mScale = 1;
    // The joints' poses, worked in each frame, and how each hung from its
    // parent as it fell.
    vector<mat4> mPoses;
    vector<mat4> mRiding;
    bool mSaid = false;
};

// An impulse on a ragdoll, and where it struck when that was said.
struct RagdollPush
{
    vec3 mImpulse{ 0.0f };
    opt<vec3> mPointMaybe;
};

// A joint's constraint and what it was made between; none while it waits for
// a body.
struct JointState
{
    JPH::Ref<JPH::TwoBodyConstraint> mConstraint;
    Entity mFirst;
    // Entity::Null: the world.
    Entity mSecond;
    // The connected body's frame from the joint's first making: the rest it
    // keeps when a body is made again.
    opt<JointFrame> mConnectedFrame;
    // The two bodies kept from colliding while it holds.
    bool mApart = false;
    // What stops it is said once, until the joint changes.
    bool mSaid = false;
};

// A vehicle's constraint and its wheels, in its order; none while it waits
// for its body.
struct VehicleState
{
    JPH::Ref<JPH::VehicleConstraint> mConstraint;
    vector<pair<Entity, WheelPlace>> mWheels;
    bool mSaid = false;
};

// The wheels under a vehicle, down to the next rigid_body.
void CollectWheels( const Scene& scene, Entity entity, vector<Entity>& wheels )
{
    for ( const Entity child : ChildrenOf( scene, entity ) )
    {
        if ( scene.Has<RigidBody>( child ) )
            continue;
        if ( scene.Has<VehicleWheel>( child ) )
            wheels.push_back( child );
        CollectWheels( scene, child, wheels );
    }
}

// The vehicle a wheel is under.
Entity VehicleOf( const Scene& scene, Entity wheel )
{
    for ( Entity at = ParentOf( scene, wheel ); scene.Alive( at ); at = ParentOf( scene, at ) )
        if ( scene.Has<Vehicle>( at ) )
            return at;
    return Entity::Null;
}

// ---- the module ---------------------------------------------------------------

class Physics final : public Module, public PhysicsWorld
{
public:
    Physics( World& world, AssetRegistry& assets ) : mWorld( world ), mAssets( assets )
    {
        mSystem.Init( 65536, 0, 65536, 16384, mBroadPhaseLayers, mLayerVsBroadPhase, mLayerPairs );
        mSystem.SetContactListener( &mContacts );

        const auto rebuild = [this]( Entity entity ) { MarkDirty( entity ); };
        Watch<BoxCollider>( { "size"_n }, rebuild );
        Watch<SphereCollider>( { "radius"_n }, rebuild );
        Watch<CapsuleCollider>( { "radius"_n, "height"_n }, rebuild );
        Watch<ConvexCollider>( { "model"_n }, rebuild );
        Watch<MeshCollider>( { "model"_n }, rebuild );
        Watch<Collision>( { "layer"_n, "ignores"_n, "trigger"_n, "friction"_n, "restitution"_n },
                          [this]( Entity entity ) {
                              MarkDirty( entity );
                              if ( mRagdolls.contains( entity ) )
                                  MarkConstraint( KeyOf( entity, Slot::Ragdoll ) );
                          } );
        Watch<RigidBody>( { "mass"_n, "friction"_n, "restitution"_n, "linear_damping"_n, "angular_damping"_n,
                            "gravity_scale"_n, "kinematic"_n },
                          rebuild );
        // A rigid_body coming or going takes in, or lets go of, the
        // colliders under it.
        const auto regroup = [this]( Entity entity ) {
            const Scene& scene = mWorld.GetScene();
            if ( not scene.Alive( entity ) )
                return;
            vector<Entity> under;
            CollectParts( scene, entity, under );
            for ( const Entity part : under )
                MarkDirty( part );
        };
        world.OnAdded<RigidBody>( regroup );
        world.OnRemoved<RigidBody>( regroup );
        Watch<CharacterController>( { "radius"_n, "height"_n, "max_slope"_n, "step_height"_n, "mass"_n }, rebuild );
        world.OnAdded<Transform>( rebuild );
        world.OnRemoved<Transform>( rebuild );
        world.OnChanged<Transform>( "scale"_n, rebuild );
        // A joint's shape made again, its rest taken anew; its motor set as it
        // goes.
        const auto rejoin = [this]( Entity entity ) { MarkJoint( entity, true ); };
        Watch<Joint>( { "kind"_n, "connected"_n, "anchor"_n, "axis"_n, "connected_anchor"_n, "min"_n, "max"_n,
                        "swing"_n, "spring"_n, "damping"_n, "collide"_n },
                      rejoin );
        const auto drive = [this]( Entity entity ) { Drive( entity ); };
        world.OnChanged<Joint>( "motor"_n, drive );
        world.OnChanged<Joint>( "target"_n, drive );
        world.OnChanged<Joint>( "max_force"_n, drive );
        // A vehicle's weight moved makes its body again, and the vehicle
        // with it.
        const auto revehicle = [this]( Entity entity ) {
            MarkDirty( entity );
            MarkConstraint( KeyOf( entity, Slot::Vehicle ) );
        };
        Watch<Vehicle>( { "engine_torque"_n, "max_rpm"_n, "mass_offset"_n, "max_tilt"_n }, revehicle );
        const auto rewheel = [this]( Entity wheel ) {
            Entity vehicle = Entity::Null;
            if ( const auto found = mWheelOf.find( wheel ); found != mWheelOf.end() )
                vehicle = found->second;
            if ( mWorld.GetScene().Alive( wheel ) )
                if ( const Entity above = VehicleOf( mWorld.GetScene(), wheel ); above != Entity::Null )
                {
                    if ( vehicle != Entity::Null and vehicle != above )
                        MarkConstraint( KeyOf( vehicle, Slot::Vehicle ) );
                    vehicle = above;
                }
            if ( vehicle != Entity::Null )
                MarkConstraint( KeyOf( vehicle, Slot::Vehicle ) );
        };
        Watch<VehicleWheel>( { "radius"_n, "width"_n, "suspension"_n, "stiffness"_n, "damping"_n, "max_steer"_n,
                               "drive"_n, "handbrake"_n, "brake_torque"_n, "grip"_n },
                             rewheel );
        const auto reragdoll = [this]( Entity entity ) { MarkConstraint( KeyOf( entity, Slot::Ragdoll ) ); };
        Watch<Ragdoll>( { "mass"_n, "thickness"_n, "min_bone"_n, "swing"_n, "twist"_n }, reragdoll );
        world.OnChanged<Ragdoll>( "stiffness"_n, [this]( Entity entity ) {
            if ( const auto found = mRagdolls.find( entity ); found != mRagdolls.end() )
                Stiffen( found->second, mWorld.GetScene().Get<Ragdoll>( entity ) );
        } );
        // One already on, its bones made before this was told - a script
        // pushed it, or asked a ray -, falls on as it does.
        world.OnChanged<Ragdoll>( "active"_n, [this, reragdoll]( Entity entity ) {
            const auto found = mRagdolls.find( entity );
            const bool made = found != mRagdolls.end() and not found->second.mBodies.empty();
            if ( made != mWorld.GetScene().Get<Ragdoll>( entity ).mActive )
                reragdoll( entity );
        } );
        // Before the animation, a later module, which shows them so and hangs
        // on their joints what is attached.
        world.AddStep( Phase::Animation, [this]( f32 ) { PoseRagdolls(); } );
        const auto teleport = [this]( Entity entity ) { Teleport( entity ); };
        world.OnChanged<Transform>( "position"_n, teleport );
        world.OnChanged<Transform>( "rotation"_n, teleport );

        world.AddStep( Phase::Physics, [this]( f32 dt ) { Step( dt ); } );
        world.GetServices().Add<PhysicsWorld>( *this );
    }

    ~Physics() override
    {
        // Joints, vehicles, ragdolls and characters first: they hold bodies
        // and the system.
        RemoveVehicles();
        RemoveRagdolls();
        for ( auto& [entity, joint] : mJoints )
            if ( joint.mConstraint )
                mSystem.RemoveConstraint( joint.mConstraint );
        mJoints.clear();
        mCharacters.clear();
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        for ( const auto& [entity, bodyId] : mBodies )
        {
            bodies.RemoveBody( bodyId );
            bodies.DestroyBody( bodyId );
        }
    }

    // ---- snapshots -------------------------------------------------------------

    Ref<const ModuleSnapshot> TrySnapshot() override
    {
        BuildDirty();
        JPH::StateRecorderImpl recorder;
        const MovingOnly filter;
        mSystem.SaveState( recorder, JPH::EStateRecorderState::All, &filter );
        for ( const Entity entity : mWorld.GetScene().EntitiesWith<CharacterController>() )
            if ( const auto found = mCharacters.find( entity ); found != mCharacters.end() )
                found->second->SaveState( recorder );
        vector<pair<Entity, JPH::uint32>> bodies;
        for ( const auto& [entity, bodyId] : mBodies )
            bodies.emplace_back( entity, bodyId.GetIndexAndSequenceNumber() );
        vector<KeptJoint> joints;
        for ( const JPH::Ref<JPH::Constraint>& constraint : mSystem.GetConstraints() )
        {
            const u64 key = constraint->GetUserData();
            KeptJoint kept{ .mKey = key, .mConnectedFrame = {} };
            if ( SlotOf( key ) == Slot::Joint )
                kept.mConnectedFrame = mJoints.at( EntityOf( key ) ).mConnectedFrame.value();
            joints.push_back( kept );
        }
        vector<pair<u64, JPH::uint32>> bones;
        for ( const auto& [entity, ragdoll] : mRagdolls )
            for ( u32 bone = 0; bone < ragdoll.mBodies.size(); ++bone )
                bones.emplace_back( JointedPairs::KeyOf( entity, bone + 1 ),
                                    ragdoll.mBodies[bone].GetIndexAndSequenceNumber() );
        return CreateRef<PhysicsSnapshot>( recorder.GetData(), std::move( bodies ), std::move( joints ),
                                           std::move( bones ), mInside );
    }

    void Restoring( OptRef<const ModuleSnapshot> snapshotMaybe ) override
    {
        // Every body goes now, so none holds an id a kept one comes back
        // under; the scene's components coming back mark what to make.
        for ( auto& [entity, joint] : mJoints )
            if ( joint.mConstraint )
                mSystem.RemoveConstraint( joint.mConstraint );
        mJoints.clear();
        RemoveVehicles();
        RemoveRagdolls();
        mDirtyConstraints.clear();
        mDirtyConstraintSet.clear();
        mKeptOrder.clear();
        mKeptFrames.clear();
        mPairs->Clear();
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        for ( const auto& [entity, bodyId] : mBodies )
        {
            bodies.RemoveBody( bodyId );
            bodies.DestroyBody( bodyId );
        }
        mBodies.clear();
        mPartOf.clear();
        mCharacters.clear();
        mWaiting.clear();
        mAwaited.clear();
        mInside.clear();
        mRestoringState.reset();
        mKeptIds.clear();
        if ( not snapshotMaybe )
            return;
        // Made by this module's type, in this world or another of the App.
        const auto& snapshot = static_cast<const PhysicsSnapshot&>( *snapshotMaybe );
        mRestoringState = snapshot.State();
        mInside = snapshot.Inside();
        for ( const auto& [entity, bodyId] : snapshot.Bodies() )
            mKeptIds[entity] = JPH::BodyID( bodyId );
        for ( const auto& [key, bodyId] : snapshot.Bones() )
            mKeptBones[key] = JPH::BodyID( bodyId );
        for ( u32 order = 0; order < snapshot.Joints().size(); ++order )
        {
            const KeptJoint& kept = snapshot.Joints()[order];
            mKeptOrder[kept.mKey] = order;
            // A ragdoll is made whole: at the place of its first joint.
            if ( SlotOf( kept.mKey ) > Slot::Ragdoll )
                mKeptOrder.try_emplace( KeyOf( EntityOf( kept.mKey ), Slot::Ragdoll ), order );
            if ( SlotOf( kept.mKey ) == Slot::Joint )
                mKeptFrames[EntityOf( kept.mKey )] = kept.mConnectedFrame;
        }
    }

    void Restored() override
    {
        // Under their own ids first, so no new body takes one of theirs.
        BuildDirty();
        if ( mRestoringState )
        {
            JPH::StateRecorderImpl recorder;
            recorder.WriteBytes( mRestoringState->data(), mRestoringState->size() );
            recorder.Rewind();
            const MovingOnly filter;
            if ( not mSystem.RestoreState( recorder, &filter ) )
                LogError( "physics: the snapshot's bodies are not the world's: it goes on from the scene" );
            else
                for ( const Entity entity : mWorld.GetScene().EntitiesWith<CharacterController>() )
                    if ( const auto found = mCharacters.find( entity ); found != mCharacters.end() )
                        found->second->RestoreState( recorder );
        }
        mRestoringState.reset();
        mKeptIds.clear();
        mKeptOrder.clear();
        mKeptFrames.clear();
        mKeptBones.clear();
    }

    // ---- PhysicsWorld ------------------------------------------------------------

    opt<RayHit> TryRaycast( vec3 from, vec3 to, span<const Name> ignores ) override
    {
        BuildDirty();
        return TryCastRay( from, to, ignores );
    }

    // The bodies as they are, none made first: what building them asks.
    opt<RayHit> TryCastRay( vec3 from, vec3 to, span<const Name> ignores = {} )
    {
        const JPH::RRayCast ray{ JPH::RVec3( ToJolt( from ) ), ToJolt( to - from ) };
        JPH::RayCastResult hit;
        if ( not mSystem.GetNarrowPhaseQuery().CastRay( ray, hit, {}, QueryLayers( mGroups, ignores ) ) )
            return nullopt;
        const JPH::BodyLockRead lock( mSystem.GetBodyLockInterface(), hit.mBodyID );
        if ( not lock.Succeeded() )
            return nullopt;
        const JPH::Body& body = lock.GetBody();
        const JPH::RVec3 point = ray.GetPointOnRay( hit.mFraction );
        return RayHit{ .mEntity = EntityOf( body.GetUserData() ),
                       .mPoint = FromJolt( JPH::Vec3( point ) ),
                       .mNormal = FromJolt( body.GetWorldSpaceSurfaceNormal( hit.mSubShapeID2, point ) ),
                       .mDistance = hit.mFraction * glm::length( to - from ) };
    }

    opt<RayHit> TrySphereCast( vec3 from, vec3 to, f32 radius, span<const Name> ignores ) override
    {
        BuildDirty();
        JPH::SphereShape sphere( max( radius, 0.001f ) );
        sphere.SetEmbedded();
        const JPH::RShapeCast cast( &sphere, JPH::Vec3::sReplicate( 1.0f ),
                                    JPH::RMat44::sTranslation( JPH::RVec3( ToJolt( from ) ) ), ToJolt( to - from ) );
        JPH::ClosestHitCollisionCollector<JPH::CastShapeCollector> collector;
        mSystem.GetNarrowPhaseQuery().CastShape( cast, JPH::ShapeCastSettings(), JPH::RVec3::sZero(), collector, {},
                                                 QueryLayers( mGroups, ignores ) );
        if ( not collector.HadHit() )
            return nullopt;
        const JPH::ShapeCastResult& hit = collector.mHit;
        const JPH::BodyLockRead lock( mSystem.GetBodyLockInterface(), hit.mBodyID2 );
        if ( not lock.Succeeded() )
            return nullopt;
        return RayHit{ .mEntity = EntityOf( lock.GetBody().GetUserData() ),
                       .mPoint = FromJolt( hit.mContactPointOn2 ),
                       .mNormal = FromJolt( -hit.mPenetrationAxis.NormalizedOr( JPH::Vec3::sZero() ) ),
                       .mDistance = hit.mFraction * glm::length( to - from ) };
    }

    vector<Entity> OverlapSphere( vec3 centre, f32 radius, span<const Name> ignores ) override
    {
        BuildDirty();
        JPH::SphereShape sphere( radius );
        sphere.SetEmbedded();
        JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> collector;
        mSystem.GetNarrowPhaseQuery().CollideShape(
            &sphere, JPH::Vec3::sReplicate( 1.0f ), JPH::RMat44::sTranslation( JPH::RVec3( ToJolt( centre ) ) ),
            JPH::CollideShapeSettings(), JPH::RVec3::sZero(), collector, {}, QueryLayers( mGroups, ignores ) );
        vector<Entity> touched;
        const JPH::BodyLockInterface& locks = mSystem.GetBodyLockInterface();
        for ( const JPH::CollideShapeResult& hit : collector.mHits )
        {
            const JPH::BodyLockRead lock( locks, hit.mBodyID2 );
            if ( not lock.Succeeded() )
                continue;
            const Entity entity = EntityOf( lock.GetBody().GetUserData() );
            if ( ranges::find( touched, entity ) == touched.end() )
                touched.push_back( entity );
        }
        return touched;
    }

    opt<vec3> TryVelocity( Entity entity ) override
    {
        const auto bodyMaybe = TryMovingBody( entity );
        if ( not bodyMaybe )
            return Awaited( entity ) ? opt<vec3>( mAwaited[entity].mVelocity ) : nullopt;
        return FromJolt( mSystem.GetBodyInterface().GetLinearVelocity( *bodyMaybe ) );
    }

    bool TrySetVelocity( Entity entity, vec3 velocity ) override
    {
        const auto bodyMaybe = TryMovingBody( entity );
        if ( bodyMaybe )
            mSystem.GetBodyInterface().SetLinearVelocity( *bodyMaybe, ToJolt( velocity ) );
        else if ( Awaited( entity ) )
            mAwaited[entity].mVelocity = velocity;
        else
            return false;
        return true;
    }

    opt<vec3> TryAngularVelocity( Entity entity ) override
    {
        const auto bodyMaybe = TryMovingBody( entity );
        if ( not bodyMaybe )
            return Awaited( entity ) ? opt<vec3>( mAwaited[entity].mAngular ) : nullopt;
        return FromJolt( mSystem.GetBodyInterface().GetAngularVelocity( *bodyMaybe ) );
    }

    bool TrySetAngularVelocity( Entity entity, vec3 velocity ) override
    {
        const auto bodyMaybe = TryMovingBody( entity );
        if ( bodyMaybe )
            mSystem.GetBodyInterface().SetAngularVelocity( *bodyMaybe, ToJolt( velocity ) );
        else if ( Awaited( entity ) )
            mAwaited[entity].mAngular = velocity;
        else
            return false;
        return true;
    }

    bool TryAddImpulse( Entity entity, vec3 impulse ) override
    {
        const auto bodyMaybe = TryMovingBody( entity );
        if ( bodyMaybe )
            mSystem.GetBodyInterface().AddImpulse( *bodyMaybe, ToJolt( impulse ) );
        else if ( Awaited( entity ) )
            mAwaited[entity].mVelocity += impulse / max( mWorld.GetScene().Get<RigidBody>( entity ).mMass, 1e-3f );
        else
            return false;
        return true;
    }

    bool TryAddForce( Entity entity, vec3 force ) override
    {
        const auto bodyMaybe = TryMovingBody( entity );
        if ( bodyMaybe )
            mSystem.GetBodyInterface().AddForce( *bodyMaybe, ToJolt( force ) );
        // Of one step alone: there is none yet to push in.
        return bodyMaybe or Awaited( entity );
    }

    opt<CharacterState> TryCharacter( Entity entity ) override
    {
        BuildAsked( entity );
        const auto found = mCharacters.find( entity );
        if ( found == mCharacters.end() )
            return nullopt;
        const JPH::CharacterVirtual& character = *found->second;
        return CharacterState{ .mVelocity = FromJolt( character.GetLinearVelocity() ),
                               .mOnGround = character.GetGroundState() == JPH::CharacterBase::EGroundState::OnGround,
                               .mGroundNormal = FromJolt( character.GetGroundNormal() ),
                               .mGroundVelocity = FromJolt( character.GetGroundVelocity() ) };
    }

    bool TrySetCharacterVelocity( Entity entity, vec3 velocity ) override
    {
        BuildAsked( entity );
        const auto found = mCharacters.find( entity );
        if ( found != mCharacters.end() )
            found->second->SetLinearVelocity( ToJolt( velocity ) );
        return found != mCharacters.end();
    }

    vec3 Gravity() const override { return FromJolt( mSystem.GetGravity() ); }

    opt<VehicleGauges> TryVehicle( Entity entity ) override
    {
        BuildDirty();
        const auto found = mVehicles.find( entity );
        const auto bodyFound = mBodies.find( entity );
        if ( found == mVehicles.end() or not found->second.mConstraint or bodyFound == mBodies.end() )
            return nullopt;
        const JPH::Body& body = *mSystem.GetBodyLockInterfaceNoLock().TryGetBody( bodyFound->second );
        return GaugesOf( *found->second.mConstraint, body );
    }

    opt<RagdollLies> TryRagdollLies( Entity entity ) override
    {
        BuildDirty();
        const auto found = mRagdolls.find( entity );
        if ( found == mRagdolls.end() or found->second.mBodies.empty() )
            return nullopt;
        const RagdollState& ragdoll = found->second;
        const auto [rest, pelvis] = FallenPelvis( ragdoll );
        RagdollLies lies{ .mPosition = pelvis.mPosition };
        const JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        for ( size_t bone = 0; bone < ragdoll.mBodies.size(); ++bone )
            lies.mVelocity +=
                FromJolt( bodies.GetLinearVelocity( ragdoll.mBodies[bone] ) ) * ragdoll.mSkeleton.mBones[bone].mShare;
        // What its toes point at as it stands.
        vec3 facing( 0.0f, 0.0f, 1.0f );
        if ( ragdoll.mSkeleton.mToe >= 0 )
        {
            const vector<ModelJoint>& joints = ragdoll.mModel.TryGet()->mJoints;
            const vec3 along( joints[static_cast<size_t>( ragdoll.mSkeleton.mToe )].mRest[3] -
                              joints[static_cast<size_t>( ragdoll.mSkeleton.mFoot )].mRest[3] );
            facing = vec3( along.x, 0.0f, along.z );
        }
        lies.mFacingUp = ( pelvis.mRotation * glm::inverse( rest.mRotation ) * facing ).y >= 0.0f;
        return lies;
    }

    bool TryPushRagdoll( Entity entity, vec3 impulse, opt<vec3> pointMaybe ) override
    {
        BuildDirty();
        const auto found = mRagdolls.find( entity );
        if ( found != mRagdolls.end() and not found->second.mBodies.empty() )
        {
            Push( found->second, RagdollPush{ impulse, pointMaybe } );
            return true;
        }
        // Switched on a moment ago, or its model still loads: pushed once its
        // bones are made.
        const auto ragdollMaybe = mWorld.GetScene().TryGet<Ragdoll>( entity );
        if ( not ragdollMaybe or not ragdollMaybe->mActive )
            return false;
        mPushes[entity].push_back( RagdollPush{ impulse, pointMaybe } );
        return true;
    }

    opt<bool> TryJointBroken( Entity entity ) override
    {
        BuildDirty();
        const auto found = mJoints.find( entity );
        if ( found == mJoints.end() or not found->second.mConstraint )
            return nullopt;
        return not found->second.mConstraint->GetEnabled();
    }

private:
    template <typename T>
    void Watch( initializer_list<Name> fields, const function<void( Entity )>& fn )
    {
        mWorld.OnAdded<T>( fn );
        mWorld.OnRemoved<T>( fn );
        for ( const Name field : fields )
            mWorld.OnChanged<T>( field, fn );
    }

    // In the order they came: bodies are made in an order a replay repeats.
    void MarkDirty( Entity entity )
    {
        if ( mDirtySet.insert( entity ).second )
            mDirty.push_back( entity );
        // A part gone is not found in the tree any more: its body is.
        if ( const auto found = mPartOf.find( entity ); found != mPartOf.end() and found->second != entity )
            MarkDirty( found->second );
    }

    void BuildDirty()
    {
        // A build asks after bodies itself - their velocities - and finds
        // them as they are.
        if ( mBuilding )
            return;
        for ( const Entity entity : mTerrains.Changed( mWorld.GetScene() ) )
            MarkDirty( entity );
        for ( const Entity entity : mScatters.Changed( mWorld.GetScene() ) )
            MarkDirty( entity );
        if ( mDirty.empty() and mDirtyConstraints.empty() )
            return;
        // A script asking in the middle of a frame finds transforms shown on
        // their way: bodies are made where the steps have them.
        mWorld.AtStep( [this] { BuildNow(); } );
    }

    // The same, and the entity's own body or character if it has none yet: a
    // script spawns a ball and throws it, before any module was told of it.
    // Told then, the body is made again with the velocity it has.
    void BuildAsked( Entity entity )
    {
        BuildDirty();
        const Scene& scene = mWorld.GetScene();
        if ( mBuilding or mBodies.contains( entity ) or mCharacters.contains( entity ) or mWaiting.contains( entity ) or
             not scene.Alive( entity ) or
             not( scene.Has<RigidBody>( entity ) or scene.Has<CharacterController>( entity ) ) )
            return;
        MarkDirty( entity );
        BuildDirty();
    }

    // Whether it is a body that moves, once the model of its collider is in:
    // who spawned it throws it at once, and need not know of that.
    bool Awaited( Entity entity ) const
    {
        const auto bodyMaybe =
            mWaiting.contains( entity ) ? mWorld.GetScene().TryGet<RigidBody>( entity ) : OptRef<const RigidBody>();
        return bodyMaybe and not bodyMaybe->mKinematic;
    }

    void BuildNow()
    {
        const ScopedFlag building( mBuilding );
        if ( mDirty.empty() )
        {
            BuildConstraints();
            return;
        }
        // Those with ids kept by a snapshot first, in the order their ids
        // were given - the order they were made in -, and no new body may
        // take one of their ids.
        const auto keptEnd = stable_partition( mDirty.begin(), mDirty.end(),
                                               [this]( Entity entity ) { return mKeptIds.contains( entity ); } );
        sort( mDirty.begin(), keptEnd,
              [this]( Entity a, Entity b ) { return mKeptIds.at( a ).GetIndex() < mKeptIds.at( b ).GetIndex(); } );
        const vector<Entity> dirty = std::exchange( mDirty, {} );
        mDirtySet.clear();
        // A part of another's body is built as that body; what it had of
        // its own goes.
        const Scene& scene = mWorld.GetScene();
        vector<Entity> owners;
        hset<Entity> seen;
        for ( const Entity entity : dirty )
        {
            Entity owner = entity;
            if ( scene.Alive( entity ) and not scene.Has<CharacterController>( entity ) and
                 HasCollider( scene, entity ) )
                owner = BodyOwnerOf( scene, entity );
            if ( owner != entity )
            {
                RemoveBody( entity );
                mCharacters.erase( entity );
            }
            if ( seen.insert( owner ).second )
                owners.push_back( owner );
        }
        for ( const Entity owner : owners )
            Build( owner );
        // A body made may be what a joint waited for.
        for ( auto& [entity, joint] : mJoints )
            if ( not joint.mConstraint )
                MarkJoint( entity, false );
        for ( auto& [entity, vehicle] : mVehicles )
            if ( not vehicle.mConstraint )
                MarkConstraint( KeyOf( entity, Slot::Vehicle ) );
        for ( auto& [entity, ragdoll] : mRagdolls )
            if ( ragdoll.mBodies.empty() )
                MarkConstraint( KeyOf( entity, Slot::Ragdoll ) );
        BuildConstraints();
    }

    // The entity's body and character as its components say now: what was
    // there goes, and what there is to make is made.
    void Build( Entity entity )
    {
        const vec3 velocity = TryVelocity( entity ).value_or( vec3( 0.0f ) );
        const vec3 angular = TryAngularVelocity( entity ).value_or( vec3( 0.0f ) );
        const auto walking = mCharacters.find( entity );
        const JPH::Vec3 walked =
            walking != mCharacters.end() ? walking->second->GetLinearVelocity() : JPH::Vec3::sZero();
        RemoveBody( entity );
        mCharacters.erase( entity );
        // Held through the build: the registry keeps a model only while
        // someone does, and the shape is made from it below.
        AssetRef<ModelAsset> held;
        if ( const auto waiting = mWaiting.find( entity ); waiting != mWaiting.end() )
        {
            held = std::move( waiting->second );
            mWaiting.erase( waiting );
        }
        const Scene& scene = mWorld.GetScene();
        if ( not scene.Alive( entity ) )
            return;
        if ( const auto controllerMaybe = scene.TryGet<CharacterController>( entity ) )
        {
            MakeCharacter( entity, *controllerMaybe );
            if ( const auto made = mCharacters.find( entity ); made != mCharacters.end() )
                made->second->SetLinearVelocity( walked );
        }
        else if ( auto madeMaybe = TryMakeBody( entity ); not madeMaybe )
            LogError( "{}: {}", Describe( scene, entity ), madeMaybe.error() );
        else if ( *madeMaybe )
        {
            const JPH::BodyID bodyId = mBodies.at( entity );
            if ( mSystem.GetBodyInterface().GetMotionType( bodyId ) == JPH::EMotionType::Dynamic )
            {
                mSystem.GetBodyInterface().SetLinearVelocity( bodyId, ToJolt( velocity ) );
                mSystem.GetBodyInterface().SetAngularVelocity( bodyId, ToJolt( angular ) );
            }
        }
        if ( not mWaiting.contains( entity ) )
            mAwaited.erase( entity );
    }

    void RemoveBody( Entity entity )
    {
        erase_if( mPartOf, [entity]( const auto& entry ) { return entry.second == entity; } );
        const auto found = mBodies.find( entity );
        if ( found == mBodies.end() )
            return;
        if ( const auto vehicle = mVehicles.find( entity ); vehicle != mVehicles.end() and vehicle->second.mConstraint )
        {
            Unvehicle( vehicle->second );
            MarkConstraint( KeyOf( entity, Slot::Vehicle ) );
        }
        // Its joints go before it, made again with it, keeping their rest.
        for ( auto& [jointEntity, joint] : mJoints )
            if ( joint.mConstraint and ( joint.mFirst == entity or joint.mSecond == entity ) )
            {
                Unjoin( joint );
                MarkJoint( jointEntity, false );
            }
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        bodies.RemoveBody( found->second );
        bodies.DestroyBody( found->second );
        mBodies.erase( found );
    }

    // ---- ragdolls ----------------------------------------------------------------

    // Bodies a character passes through: its own bones, fallen out of it.
    struct BodiesApart final : JPH::BodyFilter
    {
        bool ShouldCollide( const JPH::BodyID& bodyId ) const override
        {
            return not ranges::contains( mBodies, bodyId );
        }
        vector<JPH::BodyID> mBodies;
    };

    // Whether `entity` is `above` or anywhere under it.
    bool IsUnder( Entity entity, Entity above ) const
    {
        const Scene& scene = mWorld.GetScene();
        for ( Entity at = entity; scene.Alive( at ); at = ParentOf( scene, at ) )
            if ( at == above )
                return true;
        return false;
    }

    void Unragdoll( Entity entity, RagdollState& ragdoll )
    {
        for ( const JPH::Ref<JPH::TwoBodyConstraint>& joint : ragdoll.mJoints )
            if ( joint )
                mSystem.RemoveConstraint( joint );
        ragdoll.mJoints.clear();
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        for ( const JPH::BodyID bodyId : ragdoll.mBodies )
        {
            bodies.RemoveBody( bodyId );
            bodies.DestroyBody( bodyId );
        }
        const vector<RagdollBone>& bones = ragdoll.mSkeleton.mBones;
        for ( u32 bone = 0; bone < ragdoll.mBodies.size(); ++bone )
            ForEachApart( entity, bones, bone, [&]( u64 a, u64 b ) { mPairs->Keep( a, b, false ); } );
        ragdoll.mBodies.clear();
        ragdoll.mBefore.clear();
    }

    void RemoveRagdolls()
    {
        for ( auto& [entity, ragdoll] : mRagdolls )
            Unragdoll( entity, ragdoll );
        mRagdolls.clear();
        mPushes.clear();
    }

    // The bones kept from colliding with `bone`: the one it swings from and
    // those that swing from the same.
    template <typename F>
    static void ForEachApart( Entity entity, const vector<RagdollBone>& bones, u32 bone, F&& fn )
    {
        const i32 parent = bones[bone].mParent;
        if ( parent < 0 )
            return;
        const u64 key = JointedPairs::KeyOf( entity, bone + 1 );
        fn( key, JointedPairs::KeyOf( entity, static_cast<u32>( parent ) + 1 ) );
        for ( u32 other = 0; other < bone; ++other )
            if ( bones[other].mParent == parent )
                fn( key, JointedPairs::KeyOf( entity, other + 1 ) );
    }

    void RagdollFailed( Entity entity, RagdollState& ragdoll, string_view why )
    {
        if ( ragdoll.mSaid )
            return;
        ragdoll.mSaid = true;
        LogError( "{}: ragdoll: {}", Describe( mWorld.GetScene(), entity ), why );
    }

    // The first bone - the pelvis - at rest in the entity's space, in metres,
    // and where its body lies in the world.
    pair<Pose, Pose> FallenPelvis( const RagdollState& ragdoll )
    {
        JPH::RVec3 position;
        JPH::Quat rotation;
        mSystem.GetBodyInterface().GetPositionAndRotation( ragdoll.mBodies.front(), position, rotation );
        const ModelAsset& model = *ragdoll.mModel.TryGet();
        const Pose joint = PoseOf( JointPoses( model, nullopt )[ragdoll.mSkeleton.mBones.front().mJoint] );
        return { Pose{ .mPosition = joint.mPosition * ragdoll.mScale, .mRotation = joint.mRotation },
                 Pose{ .mPosition = FromJolt( JPH::Vec3( position ) ), .mRotation = FromJolt( rotation ) } };
    }

    // The entity moved to where its ragdoll lies, as StandingPose says - on
    // the ground under the pelvis, when there is some within reach -, and
    // said: a character controller, the camera following it, hear it.
    void StandUp( Entity entity, const Pose& rest, const Pose& pelvis )
    {
        Scene& scene = mWorld.GetScene();
        const auto transformMaybe = scene.TryGet<Transform>( entity );
        if ( not transformMaybe )
            return;
        const Pose placed = PoseOf( ComputeWorldMatrix( scene, entity ) );
        const auto groundMaybe = TryCastRay( pelvis.mPosition + vec3( 0.0f, 0.1f, 0.0f ),
                                             pelvis.mPosition - vec3( 0.0f, cGroundReach, 0.0f ) );
        const Pose standing =
            StandingPose( placed, rest, pelvis, groundMaybe ? opt<vec3>( groundMaybe->mPoint ) : nullopt );
        Place( entity, *transformMaybe, standing.mPosition, standing.mRotation, true );
        mWorld.PutThere( entity );
        scene.NotifyFieldChanged( entity, "transform"_n, "position"_n );
        scene.NotifyFieldChanged( entity, "transform"_n, "rotation"_n );
    }

    // Each bone by its share of the weight; struck at a point, by how near it
    // is too, so all of them together still take the whole of it.
    void Push( const RagdollState& ragdoll, const RagdollPush& push )
    {
        // Metres over which a blow is felt: a chest wide.
        constexpr f32 cReach = 0.25f;
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        vector<f32> shares;
        f32 all = 0.0f;
        for ( u32 bone = 0; bone < ragdoll.mBodies.size(); ++bone )
        {
            f32 share = ragdoll.mSkeleton.mBones[bone].mShare;
            if ( push.mPointMaybe )
            {
                const vec3 from = FromJolt( JPH::Vec3( bodies.GetCenterOfMassPosition( ragdoll.mBodies[bone] ) ) ) -
                                  *push.mPointMaybe;
                // A little for the farthest: a blow in the air would be lost.
                share *= 0.02f + exp( -glm::dot( from, from ) / ( cReach * cReach ) );
            }
            shares.push_back( share );
            all += share;
        }
        if ( all > 0.0f )
            for ( u32 bone = 0; bone < ragdoll.mBodies.size(); ++bone )
                bodies.AddImpulse( ragdoll.mBodies[bone], ToJolt( push.mImpulse * ( shares[bone] / all ) ) );
    }

    // Its joints as strong as it says, those that sleep woken to feel it.
    void Stiffen( const RagdollState& ragdoll, const Ragdoll& settings )
    {
        for ( const JPH::Ref<JPH::TwoBodyConstraint>& joint : ragdoll.mJoints )
            if ( joint )
                HoldPose( settings.mStiffness, settings.mMass, *joint );
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        for ( const JPH::BodyID bodyId : ragdoll.mBodies )
            bodies.ActivateBody( bodyId );
    }

    // How far under its pelvis a ragdoll let go looks for the ground, metres.
    static constexpr f32 cGroundReach = 3.0f;

    void BuildRagdoll( Entity entity )
    {
        Scene& scene = mWorld.GetScene();
        const auto ragdollMaybe = scene.Alive( entity ) ? scene.TryGet<Ragdoll>( entity ) : OptRef<Ragdoll>();
        if ( const auto found = mRagdolls.find( entity ); found != mRagdolls.end() )
        {
            const bool posed = not found->second.mBodies.empty();
            const bool lettingGo = not ragdollMaybe or not ragdollMaybe->mActive;
            // Let go, it stands up where its pelvis lies: where that is, read
            // before its bodies go.
            opt<pair<Pose, Pose>> fallenMaybe;
            if ( lettingGo and posed and scene.Alive( entity ) )
                fallenMaybe = FallenPelvis( found->second );
            Unragdoll( entity, found->second );
            if ( lettingGo )
            {
                // Its animator poses it again, out of how it lay, or it
                // stands at rest.
                if ( posed and scene.Alive( entity ) and scene.Has<SkinPose>( entity ) )
                    scene.Remove<SkinPose>( entity );
                if ( scene.Alive( entity ) )
                    if ( const auto lyingMaybe = scene.TryGet<RagdollPose>( entity ) )
                        lyingMaybe->mActive = false;
                mRagdolls.erase( found );
                if ( fallenMaybe )
                    StandUp( entity, fallenMaybe->first, fallenMaybe->second );
                return;
            }
        }
        if ( not ragdollMaybe or not ragdollMaybe->mActive )
        {
            mPushes.erase( entity );
            return;
        }
        const Ragdoll& settings = *ragdollMaybe;
        RagdollState& ragdoll = mRagdolls[entity];
        const auto modelMaybe = scene.TryGet<Model>( entity );
        if ( not modelMaybe )
            return RagdollFailed( entity, ragdoll, "no model - it goes on a skinned model" );
        auto readyMaybe = TryReadyModel( entity, modelMaybe->mAsset );
        if ( not readyMaybe )
            return RagdollFailed( entity, ragdoll, readyMaybe.error() );
        if ( not *readyMaybe )
            return;
        mWaiting.erase( entity );
        ragdoll.mModel = std::move( **readyMaybe );
        const ModelAsset& model = *ragdoll.mModel.TryGet();
        const vec3 scale = glm::abs( WorldScale( scene, entity ) );
        ragdoll.mScale = ( scale.x + scale.y + scale.z ) / 3.0f;
        ragdoll.mSkeleton = MakeRagdollSkeleton( model, settings, ragdoll.mScale );
        if ( ragdoll.mSkeleton.mBones.empty() )
            return RagdollFailed( entity, ragdoll, "its model has no skeleton" );
        ragdoll.mSaid = false;

        // Each bone where its joint is posed now.
        const Pose placed = PoseOf( ComputeWorldMatrix( scene, entity ) );
        const auto skinMaybe = scene.TryGet<SkinPose>( entity );
        const vector<mat4> poses = JointPoses( model, skinMaybe );
        ragdoll.mRiding = FromParents( model, poses );
        // One who falls as he runs falls on the way he ran, his legs in the
        // middle of their step.
        const vector<JointGoing> limbs = JointsGoing( model, skinMaybe, ragdoll.mScale );
        vec3 going( 0.0f );
        for ( Entity at = entity; scene.Alive( at ); at = ParentOf( scene, at ) )
            if ( const auto character = mCharacters.find( at ); character != mCharacters.end() )
            {
                going = FromJolt( character->second->GetLinearVelocity() );
                break;
            }
        const vector<RagdollBone>& bones = ragdoll.mSkeleton.mBones;
        vector<mat4> bodyPoses;
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        for ( u32 bone = 0; bone < bones.size(); ++bone )
        {
            const RagdollBone& made = bones[bone];
            const Pose joint = PoseOf( poses[made.mJoint] );
            const vec3 position = placed.mPosition + placed.mRotation * ( joint.mPosition * ragdoll.mScale );
            const quat rotation = glm::normalize( placed.mRotation * joint.mRotation );
            bodyPoses.push_back( glm::translate( mat4( 1.0f ), position ) * glm::mat4_cast( rotation ) );

            // A capsule from the joint to the tip, in the joint's space.
            const vec3 tip = made.mTip * ragdoll.mScale;
            const f32 radius = made.mRadius * ragdoll.mScale;
            const f32 halfCylinder = glm::length( tip ) * 0.5f - radius;
            JPH::RefConst<JPH::ShapeSettings> core;
            if ( halfCylinder > 0.0f )
                core = new JPH::CapsuleShapeSettings( halfCylinder, radius );
            else
                core = new JPH::SphereShapeSettings( max( glm::length( tip ) * 0.5f, radius ) );
            const JPH::ShapeSettings::ShapeResult shape =
                JPH::RotatedTranslatedShapeSettings(
                    ToJolt( tip * 0.5f ), JPH::Quat::sFromTo( JPH::Vec3::sAxisY(), ToJolt( glm::normalize( tip ) ) ),
                    core )
                    .Create();
            JPH::BodyCreationSettings body( shape.Get(), JPH::RVec3( ToJolt( position ) ), ToJolt( rotation ),
                                            JPH::EMotionType::Dynamic, LayerOf( entity, LayerKind::Moving ) );
            body.mUserData = UserDataOf( entity );
            body.mCollisionGroup =
                JPH::CollisionGroup( mPairs, static_cast<JPH::uint32>( UserDataOf( entity ) ), bone + 1 );
            body.mFriction = 0.6f;
            // Jolt's is the velocity of a body's middle, not of its joint.
            const JointGoing& limb = limbs[made.mJoint];
            const vec3 turning = placed.mRotation * limb.mTurning;
            body.mLinearVelocity =
                ToJolt( going + placed.mRotation * limb.mVelocity + glm::cross( turning, rotation * ( tip * 0.5f ) ) );
            body.mAngularVelocity = ToJolt( turning );
            body.mLinearDamping = 0.05f;
            body.mAngularDamping = 0.3f;
            // A chain of joints kept within its limits as it lands takes more
            // of the solver than a lone body.
            body.mNumVelocityStepsOverride = 20;
            body.mNumPositionStepsOverride = 8;
            body.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
            body.mMassPropertiesOverride.mMass = max( settings.mMass * made.mShare, 0.01f );
            const auto kept = mKeptBones.find( JointedPairs::KeyOf( entity, bone + 1 ) );
            JPH::Body* created =
                kept != mKeptBones.end() ? bodies.CreateBodyWithID( kept->second, body ) : bodies.CreateBody( body );
            if ( created == nullptr )
            {
                Unragdoll( entity, ragdoll );
                return RagdollFailed( entity, ragdoll, "no room for its bodies" );
            }
            bodies.AddBody( created->GetID(), JPH::EActivation::Activate );
            ragdoll.mBodies.push_back( created->GetID() );
        }

        // Each bone held to the one above at its joint, as they stand now.
        const JPH::BodyLockInterfaceNoLock& locks = mSystem.GetBodyLockInterfaceNoLock();
        ragdoll.mJoints.resize( bones.size() );
        for ( u32 bone = 0; bone < bones.size(); ++bone )
        {
            ForEachApart( entity, bones, bone, [&]( u64 a, u64 b ) { mPairs->Keep( a, b, true ); } );
            if ( bones[bone].mParent < 0 )
                continue;
            const auto parent = static_cast<u32>( bones[bone].mParent );
            BoneJoint joint = MakeBoneJoint( ragdoll.mSkeleton, bone, poses );
            // From the model's units to the bodies' metres.
            joint.mAbove.mPoint *= ragdoll.mScale;
            auto madeMaybe = TryMakeConstraint( joint.mJoint, *locks.TryGetBody( ragdoll.mBodies[parent] ),
                                                joint.mAbove, *locks.TryGetBody( ragdoll.mBodies[bone] ), joint.mOwn );
            if ( not madeMaybe )
                continue;
            ragdoll.mJoints[bone] = *madeMaybe;
            ragdoll.mJoints[bone]->SetUserData( KeyOf( entity, static_cast<Slot>( 2 + bone ) ) );
            mSystem.AddConstraint( ragdoll.mJoints[bone] );
        }
        Stiffen( ragdoll, settings );
        if ( const auto pushes = mPushes.find( entity ); pushes != mPushes.end() )
        {
            for ( const RagdollPush& push : pushes->second )
                Push( ragdoll, push );
            mPushes.erase( pushes );
        }
    }

    // Each active ragdoll's model drawn as its bones lie.
    Pose PoseOfBody( JPH::BodyID bodyId )
    {
        JPH::RVec3 position;
        JPH::Quat rotation;
        mSystem.GetBodyInterface().GetPositionAndRotation( bodyId, position, rotation );
        return Pose{ .mPosition = FromJolt( JPH::Vec3( position ) ), .mRotation = FromJolt( rotation ) };
    }

    void PoseRagdolls()
    {
        Scene& scene = mWorld.GetScene();
        const f32 alpha = mWorld.ShownAlpha();
        for ( auto& [entity, ragdoll] : mRagdolls )
        {
            if ( ragdoll.mBodies.empty() or not scene.Alive( entity ) )
                continue;
            const ModelAsset& model = *ragdoll.mModel.TryGet();
            const Pose placed = PoseOf( ComputeWorldMatrix( scene, entity ) );
            const quat back = glm::inverse( placed.mRotation );
            ragdoll.mPoses.resize( model.mJoints.size() );
            for ( u32 bone = 0; bone < ragdoll.mBodies.size(); ++bone )
            {
                Pose now = PoseOfBody( ragdoll.mBodies[bone] );
                if ( ragdoll.mBefore.size() == ragdoll.mBodies.size() )
                {
                    const Pose& before = ragdoll.mBefore[bone];
                    now.mPosition = glm::mix( before.mPosition, now.mPosition, alpha );
                    now.mRotation = glm::slerp( before.mRotation, now.mRotation, alpha );
                }
                const vec3 at = back * ( now.mPosition - placed.mPosition ) / ragdoll.mScale;
                ragdoll.mPoses[ragdoll.mSkeleton.mBones[bone].mJoint] =
                    glm::translate( mat4( 1.0f ), at ) * glm::mat4_cast( back * now.mRotation );
            }
            const auto skinMaybe = scene.TryGet<SkinPose>( entity );
            SkinPose& skin = skinMaybe ? *skinMaybe : scene.Add<SkinPose>( entity );
            PoseSkin( model, ragdoll.mSkeleton, ragdoll.mRiding, ragdoll.mPoses, skin );
            const auto lyingMaybe = scene.TryGet<RagdollPose>( entity );
            RagdollPose& lying = lyingMaybe ? *lyingMaybe : scene.Add<RagdollPose>( entity );
            lying.mPoses = ragdoll.mPoses;
            lying.mFirst = ragdoll.mSkeleton.mBones.front().mJoint;
            lying.mPlace = glm::translate( mat4( 1.0f ), placed.mPosition ) * glm::mat4_cast( placed.mRotation ) *
                           glm::scale( mat4( 1.0f ), vec3( ragdoll.mScale ) );
            lying.mActive = true;
        }
    }

    // ---- vehicles ----------------------------------------------------------------

    // Its constraint out of the system, and its wheels' children back on
    // their own.
    void Unvehicle( VehicleState& vehicle )
    {
        if ( vehicle.mConstraint )
        {
            mSystem.RemoveStepListener( vehicle.mConstraint );
            mSystem.RemoveConstraint( vehicle.mConstraint );
            vehicle.mConstraint = nullptr;
        }
        Scene& scene = mWorld.GetScene();
        for ( const auto& [wheel, place] : vehicle.mWheels )
        {
            if ( scene.Alive( wheel ) )
                for ( const Entity child : ChildrenOf( scene, wheel ) )
                    if ( scene.Has<ParentOffset>( child ) )
                        scene.Remove<ParentOffset>( child );
            mWheelOf.erase( wheel );
        }
        vehicle.mWheels.clear();
    }

    void RemoveVehicles()
    {
        for ( auto& [entity, vehicle] : mVehicles )
            Unvehicle( vehicle );
        mVehicles.clear();
        mWheelOf.clear();
    }

    void VehicleFailed( Entity entity, VehicleState& vehicle, string_view why )
    {
        if ( vehicle.mSaid or not mWaiting.empty() )
            return;
        vehicle.mSaid = true;
        LogError( "{}: vehicle: {}", Describe( mWorld.GetScene(), entity ), why );
    }

    void BuildVehicle( Entity entity )
    {
        const Scene& scene = mWorld.GetScene();
        const auto vehicleMaybe = scene.Alive( entity ) ? scene.TryGet<Vehicle>( entity ) : OptRef<const Vehicle>();
        if ( not vehicleMaybe )
        {
            if ( const auto found = mVehicles.find( entity ); found != mVehicles.end() )
            {
                Unvehicle( found->second );
                mVehicles.erase( found );
            }
            return;
        }
        VehicleState& state = mVehicles[entity];
        Unvehicle( state );
        const auto body = mBodies.find( entity );
        if ( body == mBodies.end() or
             mSystem.GetBodyInterface().GetMotionType( body->second ) != JPH::EMotionType::Dynamic )
            return VehicleFailed( entity, state, "no body that moves - it goes on a rigid_body with colliders" );
        vector<Entity> wheels;
        CollectWheels( scene, entity, wheels );
        if ( wheels.empty() )
            return VehicleFailed( entity, state, "no wheels - entities under it with a vehicle_wheel" );
        vector<WheelPlace> places;
        for ( const Entity wheel : wheels )
        {
            const WheelPlace place{ .mWheel = scene.Get<VehicleWheel>( wheel ),
                                    .mPosition = PoseOf( PlacementIn( scene, entity, wheel ) ).mPosition };
            places.push_back( place );
            state.mWheels.emplace_back( wheel, place );
            mWheelOf[wheel] = entity;
        }
        JPH::Body& made = *mSystem.GetBodyLockInterfaceNoLock().TryGetBody( body->second );
        state.mConstraint = MakeVehicle( *vehicleMaybe, places, made, made.GetObjectLayer() );
        state.mConstraint->SetUserData( KeyOf( entity, Slot::Vehicle ) );
        state.mSaid = false;
        mSystem.AddConstraint( state.mConstraint );
        mSystem.AddStepListener( state.mConstraint );
    }

    // The drivers' hands and feet, before the step.
    void SteerVehicles()
    {
        const Scene& scene = mWorld.GetScene();
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        for ( const Entity entity : scene.EntitiesWith<Vehicle>() )
        {
            const auto found = mVehicles.find( entity );
            if ( found == mVehicles.end() or not found->second.mConstraint )
                continue;
            const Vehicle& vehicle = scene.Get<Vehicle>( entity );
            Steer( vehicle, *found->second.mConstraint );
            // A driver's touch wakes a vehicle that went to sleep.
            if ( vehicle.mThrottle != 0.0f or vehicle.mSteer != 0.0f )
                bodies.ActivateBody( mBodies.at( entity ) );
        }
    }

    // What the level's waters bear of the bodies in them, before the step.
    void Float( f32 dt )
    {
        Scene& scene = mWorld.GetScene();
        const vector<WaterPlace> waters = WatersOf( scene );
        if ( waters.empty() )
            return;
        BUBBLE_PROFILE_ZONE_NAMED( "Physics: water" );
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        const auto bear = [&]( JPH::BodyID bodyId, f32 buoyancy, f32 gravityScale ) {
            // Asleep on the bottom, it is not to be woken by what cannot lift it.
            if ( buoyancy <= 1.0f and not bodies.IsActive( bodyId ) )
                return;
            const vec3 middle = FromJolt( JPH::Vec3( bodies.GetCenterOfMassPosition( bodyId ) ) );
            if ( const auto surfaceMaybe = TrySurfaceAt( waters, middle ) )
                (void)bodies.ApplyBuoyancyImpulse( bodyId, JPH::RVec3( middle.x, surfaceMaybe->mHeight, middle.z ),
                                                   ToJolt( surfaceMaybe->mUp ), buoyancy, 0.6f, 0.25f,
                                                   JPH::Vec3::sZero(), mSystem.GetGravity() * gravityScale, dt );
        };
        for ( const Entity entity : scene.EntitiesWith<RigidBody>() )
            if ( const auto found = mBodies.find( entity );
                 found != mBodies.end() and bodies.GetMotionType( found->second ) == JPH::EMotionType::Dynamic )
            {
                const RigidBody& body = scene.Get<RigidBody>( entity );
                bear( found->second, max( body.mBuoyancy, 0.0f ), body.mGravityScale );
            }
        // A body gone limp barely floats.
        for ( const auto& [entity, ragdoll] : mRagdolls )
            for ( const JPH::BodyID bone : ragdoll.mBodies )
                bear( bone, 1.1f, 1.0f );
    }

    // Each wheel's children where the wheel is now: turned, steered, sprung.
    void PlaceWheels()
    {
        Scene& scene = mWorld.GetScene();
        for ( const Entity entity : scene.EntitiesWith<Vehicle>() )
        {
            const auto found = mVehicles.find( entity );
            if ( found == mVehicles.end() or not found->second.mConstraint )
                continue;
            const VehicleState& vehicle = found->second;
            for ( u32 index = 0; index < vehicle.mWheels.size(); ++index )
            {
                const auto& [wheel, place] = vehicle.mWheels[index];
                if ( not scene.Alive( wheel ) )
                    continue;
                const mat4 offset = WheelOffset( *vehicle.mConstraint, index, place );
                for ( const Entity child : ChildrenOf( scene, wheel ) )
                    if ( const auto offsetMaybe = scene.TryGet<ParentOffset>( child ) )
                        offsetMaybe->mMatrix = offset;
                    else
                        scene.Add<ParentOffset>( child, ParentOffset{ offset } );
            }
        }
    }

    // ---- joints ------------------------------------------------------------------

    // `fresh`: its fields changed, so its rest is taken again from how the
    // bodies stand.
    void MarkJoint( Entity entity, bool fresh )
    {
        if ( fresh )
            if ( const auto found = mJoints.find( entity ); found != mJoints.end() )
            {
                found->second.mConnectedFrame.reset();
                found->second.mSaid = false;
            }
        MarkConstraint( KeyOf( entity, Slot::Joint ) );
    }

    // The motor as the component has it now, on a joint made.
    void Drive( Entity entity )
    {
        const auto found = mJoints.find( entity );
        const auto jointMaybe = mWorld.GetScene().TryGet<Joint>( entity );
        if ( found == mJoints.end() or not found->second.mConstraint or not jointMaybe )
        {
            MarkJoint( entity, false );
            return;
        }
        ApplyMotor( *jointMaybe, *found->second.mConstraint );
        Wake( found->second );
    }

    void Wake( const JointState& joint )
    {
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        for ( const Entity entity : { joint.mFirst, joint.mSecond } )
            if ( const auto found = mBodies.find( entity ); found != mBodies.end() )
                bodies.ActivateBody( found->second );
    }

    void Unjoin( JointState& joint )
    {
        if ( not joint.mConstraint )
            return;
        mSystem.RemoveConstraint( joint.mConstraint );
        joint.mConstraint = nullptr;
        Apart( joint, false );
    }

    // The two bodies kept from colliding while the joint holds, unless it
    // says they collide.
    void Apart( const JointState& joint, bool apart )
    {
        if ( joint.mSecond == Entity::Null or not joint.mApart )
            return;
        mPairs->Keep( JointedPairs::KeyOf( joint.mFirst ), JointedPairs::KeyOf( joint.mSecond ), apart );
    }

    void MarkConstraint( u64 key )
    {
        if ( mDirtyConstraintSet.insert( key ).second )
            mDirtyConstraints.push_back( key );
    }

    // Joints and vehicles: those a snapshot kept first, in Jolt's order
    // then, as it restores each by its place.
    void BuildConstraints()
    {
        if ( mDirtyConstraints.empty() )
            return;
        const auto keptEnd = stable_partition( mDirtyConstraints.begin(), mDirtyConstraints.end(),
                                               [this]( u64 key ) { return mKeptOrder.contains( key ); } );
        sort( mDirtyConstraints.begin(), keptEnd,
              [this]( u64 a, u64 b ) { return mKeptOrder.at( a ) < mKeptOrder.at( b ); } );
        const vector<u64> dirty = std::exchange( mDirtyConstraints, {} );
        mDirtyConstraintSet.clear();
        // A ragdoll is made whole, at the first of its keys.
        hset<Entity> ragdolls;
        for ( const u64 key : dirty )
            if ( SlotOf( key ) == Slot::Joint )
                BuildJoint( EntityOf( key ) );
            else if ( SlotOf( key ) == Slot::Vehicle )
                BuildVehicle( EntityOf( key ) );
            else if ( ragdolls.insert( EntityOf( key ) ).second )
                BuildRagdoll( EntityOf( key ) );
    }

    // The body an entity is part of, or none.
    opt<JPH::BodyID> TryBodyOf( Entity entity, Entity& owner )
    {
        owner = BodyOwnerOf( mWorld.GetScene(), entity );
        const auto found = mBodies.find( owner );
        if ( found == mBodies.end() )
            return nullopt;
        return found->second;
    }

    // Said once, until the joint changes; nothing said while a model loads.
    void JointFailed( Entity entity, JointState& joint, string_view why )
    {
        if ( joint.mSaid or not mWaiting.empty() )
            return;
        joint.mSaid = true;
        LogError( "{}: joint: {}", Describe( mWorld.GetScene(), entity ), why );
    }

    void BuildJoint( Entity entity )
    {
        const Scene& scene = mWorld.GetScene();
        const auto jointMaybe = scene.Alive( entity ) ? scene.TryGet<Joint>( entity ) : OptRef<const Joint>();
        if ( not jointMaybe )
        {
            if ( const auto found = mJoints.find( entity ); found != mJoints.end() )
            {
                Unjoin( found->second );
                mJoints.erase( found );
            }
            return;
        }
        const Joint& joint = *jointMaybe;
        JointState& state = mJoints[entity];
        Unjoin( state );

        Entity first;
        const auto firstMaybe = TryBodyOf( entity, first );
        if ( not firstMaybe )
            return JointFailed( entity, state, "no body to hold - a collider is missing" );
        Entity second = Entity::Null;
        opt<JPH::BodyID> secondMaybe;
        Entity target = Entity::Null;
        if ( not joint.mConnected.mPath.Empty() )
        {
            const auto targetMaybe = TryResolve( scene, joint.mConnected, entity );
            if ( not targetMaybe )
                return JointFailed( entity, state, "connected: " + targetMaybe.error() );
            target = *targetMaybe;
            secondMaybe = TryBodyOf( target, second );
            if ( not secondMaybe )
                return JointFailed( entity, state,
                                    format( "connected: {} has no body - a collider is missing",
                                            PathOf( scene, target ).mPath.String() ) );
            if ( *secondMaybe == *firstMaybe )
                return JointFailed( entity, state, "connected: the body it is part of already" );
        }

        const JPH::BodyLockInterfaceNoLock& locks = mSystem.GetBodyLockInterfaceNoLock();
        JPH::Body& firstBody = *locks.TryGetBody( *firstMaybe );
        JPH::Body& secondBody = secondMaybe ? *locks.TryGetBody( *secondMaybe ) : JPH::Body::sFixedToWorld;
        const auto poseOf = []( const JPH::Body& body ) {
            if ( &body == &JPH::Body::sFixedToWorld )
                return mat4( 1.0f );
            return glm::translate( mat4( 1.0f ), FromJolt( JPH::Vec3( body.GetPosition() ) ) ) *
                   glm::mat4_cast( FromJolt( body.GetRotation() ) );
        };

        // On its own body, as the scene places it there.
        const vec3 axis = glm::length( joint.mAxis ) > 0.0f ? glm::normalize( joint.mAxis ) : vec3( 1.0f, 0.0f, 0.0f );
        const JointFrame own{ joint.mAnchor, axis, FromJolt( ToJolt( axis ).GetNormalizedPerpendicular() ) };
        const JointFrame inFirst = Transformed( PlacementIn( scene, first, entity ), own );
        // On the other, as they stand when it is first made; kept after.
        if ( const auto kept = mKeptFrames.find( entity ); kept != mKeptFrames.end() )
            state.mConnectedFrame = kept->second;
        if ( not state.mConnectedFrame )
        {
            JointFrame inSecond =
                Transformed( glm::inverse( poseOf( secondBody ) ), Transformed( poseOf( firstBody ), inFirst ) );
            if ( joint.mKind == "distance"_n )
                inSecond.mPoint =
                    target == Entity::Null
                        ? joint.mConnectedAnchor
                        : vec3( PlacementIn( scene, second, target ) * vec4( joint.mConnectedAnchor, 1.0f ) );
            state.mConnectedFrame = inSecond;
        }

        // The entity's body second: a slider's position, a hinge's angle are
        // how far it went from what it is held to.
        auto madeMaybe = TryMakeConstraint( joint, secondBody, *state.mConnectedFrame, firstBody, inFirst );
        if ( not madeMaybe )
            return JointFailed( entity, state, madeMaybe.error() );
        state.mConstraint = *madeMaybe;
        state.mConstraint->SetUserData( KeyOf( entity, Slot::Joint ) );
        state.mFirst = first;
        state.mSecond = second;
        state.mApart = not joint.mCollide;
        state.mSaid = false;
        mSystem.AddConstraint( state.mConstraint );
        Apart( state, true );
        Wake( state );
    }

    // Joints that held more than they bear give way, and their scripts hear.
    void Break( f32 dt )
    {
        const Scene& scene = mWorld.GetScene();
        for ( const Entity entity : scene.EntitiesWith<Joint>() )
        {
            const f32 most = scene.Get<Joint>( entity ).mBreakForce;
            const auto found = mJoints.find( entity );
            if ( most <= 0.0f or found == mJoints.end() or not found->second.mConstraint or
                 not found->second.mConstraint->GetEnabled() )
                continue;
            if ( HeldForce( *found->second.mConstraint, dt ) <= most )
                continue;
            found->second.mConstraint->SetEnabled( false );
            Wake( found->second );
            mWorld.GetEvents().Emit( ScriptCall{ entity, "on_joint_break"_n, {} } );
        }
    }

    // The collider's shape at `scale`; nothing while a mesh's model loads.
    expected<opt<JPH::RefConst<JPH::Shape>>, string> TryShape( Entity entity, vec3 scale )
    {
        const Scene& scene = mWorld.GetScene();
        scale = glm::abs( scale );
        vector<string> colliders;
        opt<JPH::ShapeSettings::ShapeResult> made;
        if ( const auto boxMaybe = scene.TryGet<BoxCollider>( entity ) )
        {
            colliders.push_back( "box_collider" );
            const vec3 half = boxMaybe->mSize * scale * 0.5f;
            const f32 smallest = min( { half.x, half.y, half.z } );
            if ( smallest <= 0.0f )
                return unexpected( "box_collider.size: every side above 0"s );
            made = JPH::BoxShapeSettings( ToJolt( half ), min( JPH::cDefaultConvexRadius, smallest * 0.5f ) ).Create();
        }
        if ( const auto sphereMaybe = scene.TryGet<SphereCollider>( entity ) )
        {
            colliders.push_back( "sphere_collider" );
            const f32 radius = sphereMaybe->mRadius * max( { scale.x, scale.y, scale.z } );
            if ( radius <= 0.0f )
                return unexpected( "sphere_collider.radius: above 0"s );
            if ( not made )
                made = JPH::SphereShapeSettings( radius ).Create();
        }
        if ( const auto capsuleMaybe = scene.TryGet<CapsuleCollider>( entity ) )
        {
            colliders.push_back( "capsule_collider" );
            if ( not made )
            {
                auto capsuleShapeMaybe = TryCapsule( capsuleMaybe->mRadius * max( scale.x, scale.z ),
                                                     capsuleMaybe->mHeight * scale.y, 0.0f );
                if ( not capsuleShapeMaybe )
                    return unexpected( "capsule_collider: " + capsuleShapeMaybe.error() );
                made = std::move( *capsuleShapeMaybe );
            }
        }
        if ( const auto convexMaybe = scene.TryGet<ConvexCollider>( entity ) )
        {
            colliders.push_back( "convex_collider" );
            if ( not made )
            {
                auto convexShapeMaybe = TryConvex( entity, convexMaybe->mModel, scale );
                if ( not convexShapeMaybe )
                    return unexpected( "convex_collider: " + convexShapeMaybe.error() );
                if ( not *convexShapeMaybe )
                    return opt<JPH::RefConst<JPH::Shape>>();
                made = std::move( **convexShapeMaybe );
            }
        }
        if ( const auto meshMaybe = scene.TryGet<MeshCollider>( entity ) )
        {
            colliders.push_back( "mesh_collider" );
            if ( not made )
            {
                auto meshShapeMaybe = TryMesh( entity, meshMaybe->mModel, scale );
                if ( not meshShapeMaybe )
                    return unexpected( "mesh_collider: " + meshShapeMaybe.error() );
                if ( not *meshShapeMaybe )
                    return opt<JPH::RefConst<JPH::Shape>>();
                made = std::move( **meshShapeMaybe );
            }
        }
        if ( const auto terrainMaybe = TryTerrain( scene, entity ) )
        {
            colliders.push_back( "terrain" );
            if ( not made )
                made = HeightField( *terrainMaybe, scale );
        }
        if ( HasTrunks( scene, entity ) )
        {
            colliders.push_back( "scatter" );
            if ( not made )
                made = Trunks( *scene.Get<ScatterRuntime>( entity ).mLayout,
                               PoseOf( ComputeWorldMatrix( scene, entity ) ) );
        }
        if ( colliders.size() > 1 )
        {
            string names;
            for ( const string& name : colliders )
                names += ( names.empty() ? "" : ", " ) + name;
            LogError( "{}: one collider an entity, it has {}: the {} counts", Describe( scene, entity ), names,
                      colliders.front() );
        }
        if ( not made )
            return opt<JPH::RefConst<JPH::Shape>>();
        if ( made->HasError() )
            return unexpected( string( made->GetError().c_str() ) );
        return opt<JPH::RefConst<JPH::Shape>>( made->Get() );
    }

    // A scatter's trunks, which are where they are in the world, for a body
    // posed so.
    static JPH::ShapeSettings::ShapeResult Trunks( const ScatterLayout& layout, const Pose& pose )
    {
        const quat back = glm::conjugate( pose.mRotation );
        JPH::StaticCompoundShapeSettings trunks;
        for ( const auto& [foot, height] : layout.mTrunks )
        {
            const f32 half = height * 0.5f;
            const vec3 middle = vec3( foot ) + vec3( 0.0f, half, 0.0f );
            const f32 edge = min( { JPH::cDefaultConvexRadius, foot.w * 0.5f, half * 0.5f } );
            trunks.AddShape( ToJolt( back * ( middle - pose.mPosition ) ), ToJolt( back ),
                             new JPH::CylinderShapeSettings( half, foot.w, edge ) );
        }
        return trunks.Create();
    }

    // Upright, `height` from end to end, its centre `lift` above the origin;
    // a sphere when too short for a cylinder between the caps.
    static expected<JPH::ShapeSettings::ShapeResult, string> TryCapsule( f32 radius, f32 height, f32 lift )
    {
        if ( radius <= 0.0f or height <= 0.0f )
            return unexpected( "radius and height above 0"s );
        const f32 halfCylinder = height * 0.5f - radius;
        JPH::RefConst<JPH::ShapeSettings> core;
        if ( halfCylinder > 0.0f )
            core = new JPH::CapsuleShapeSettings( halfCylinder, radius );
        else
            core = new JPH::SphereShapeSettings( radius );
        if ( lift == 0.0f )
            return core->Create();
        return JPH::RotatedTranslatedShapeSettings( JPH::Vec3( 0.0f, lift, 0.0f ), JPH::Quat::sIdentity(), core )
            .Create();
    }

    // The model a collider is made of, loaded; nothing while it loads - the
    // entity is built again when it is in.
    expected<opt<AssetRef<ModelAsset>>, string> TryReadyModel( Entity entity, const AssetId& modelId )
    {
        if ( not modelId )
            return unexpected( "no model chosen"s );
        AssetRef<ModelAsset> modelRef = mAssets.Load<ModelAsset>( modelId );
        if ( modelRef.State() == AssetState::Loading )
        {
            mWaiting[entity] = std::move( modelRef );
            return opt<AssetRef<ModelAsset>>();
        }
        // It waits no more: a part of a body, left there, would have it made
        // again in every step.
        mWaiting.erase( entity );
        if ( not modelRef.TryGet() )
            return unexpected( modelRef.Entry().Error() );
        return opt<AssetRef<ModelAsset>>( std::move( modelRef ) );
    }

    // The terrain's points, its squares cut as they are drawn.
    static JPH::ShapeSettings::ShapeResult HeightField( const TerrainAsset& terrain, vec3 scale )
    {
        const f32 half = terrain.Size() * 0.5f;
        JPH::HeightFieldShapeSettings settings( terrain.mHeights.data(), ToJolt( vec3( -half, 0.0f, -half ) * scale ),
                                                ToJolt( vec3( terrain.mStep, 1.0f, terrain.mStep ) * scale ),
                                                terrain.mSide );
        // Half a centimeter off at most.
        settings.mBitsPerSample = settings.CalculateBitsPerSampleForError( 0.005f );
        return settings.Create();
    }

    // The hull of the model's points, scaled; nothing while it loads.
    expected<opt<JPH::ShapeSettings::ShapeResult>, string> TryConvex( Entity entity,
                                                                      const AssetId& modelId,
                                                                      vec3 scale )
    {
        auto readyMaybe = TryReadyModel( entity, modelId );
        if ( not readyMaybe )
            return unexpected( std::move( readyMaybe.error() ) );
        if ( not *readyMaybe )
            return opt<JPH::ShapeSettings::ShapeResult>();
        const AssetRef<ModelAsset>& modelRef = **readyMaybe;
        JPH::Array<JPH::Vec3> points;
        for ( const ModelMesh& mesh : modelRef.TryGet()->mMeshes )
            for ( const ModelVertex& vertex : mesh.mVertices )
                points.push_back( ToJolt( vertex.mPosition * scale ) );
        if ( points.size() < 4 )
            return unexpected( format( "{} has too few points to wrap", modelRef.Entry().Path().String() ) );
        return opt<JPH::ShapeSettings::ShapeResult>( JPH::ConvexHullShapeSettings( points ).Create() );
    }

    // The model's triangles, scaled; nothing while it loads.
    expected<opt<JPH::ShapeSettings::ShapeResult>, string> TryMesh( Entity entity, const AssetId& modelId, vec3 scale )
    {
        auto readyMaybe = TryReadyModel( entity, modelId );
        if ( not readyMaybe )
            return unexpected( std::move( readyMaybe.error() ) );
        if ( not *readyMaybe )
            return opt<JPH::ShapeSettings::ShapeResult>();
        const AssetRef<ModelAsset>& modelRef = **readyMaybe;
        const auto modelMaybe = modelRef.TryGet();
        JPH::VertexList vertices;
        JPH::IndexedTriangleList triangles;
        for ( const ModelMesh& mesh : modelMaybe->mMeshes )
        {
            const auto base = static_cast<JPH::uint32>( vertices.size() );
            for ( const ModelVertex& vertex : mesh.mVertices )
            {
                const vec3 at = vertex.mPosition * scale;
                vertices.push_back( JPH::Float3( at.x, at.y, at.z ) );
            }
            if ( mesh.mLods.empty() )
                continue;
            const vector<u32>& indices = mesh.mLods.front().mIndices;
            for ( size_t i = 0; i + 2 < indices.size(); i += 3 )
                triangles.push_back(
                    JPH::IndexedTriangle( base + indices[i], base + indices[i + 1], base + indices[i + 2], 0 ) );
        }
        if ( triangles.empty() )
            return unexpected( format( "{} has no triangles", modelRef.Entry().Path().String() ) );
        return opt<JPH::ShapeSettings::ShapeResult>(
            JPH::MeshShapeSettings( std::move( vertices ), std::move( triangles ) ).Create() );
    }

    // False when there is nothing to make: no collider, a model loading.
    expected<bool, string> TryMakeBody( Entity entity )
    {
        const Scene& scene = mWorld.GetScene();
        const Pose pose = PoseOf( ComputeWorldMatrix( scene, entity ) );
        const auto bodyMaybe = scene.TryGet<RigidBody>( entity );
        const auto isMesh = [&scene]( Entity part ) {
            return ( scene.Has<MeshCollider>( part ) or TryTerrain( scene, part ) ) and
                   not scene.Has<BoxCollider>( part ) and not scene.Has<SphereCollider>( part ) and
                   not scene.Has<CapsuleCollider>( part ) and not scene.Has<ConvexCollider>( part );
        };
        const auto nameOf = [&scene]( Entity part ) {
            return scene.Has<MeshCollider>( part ) ? "mesh_collider" : "terrain";
        };

        // The colliders that make the body: its own, and with a rigid_body
        // those under it.
        vector<Entity> parts;
        if ( HasCollider( scene, entity ) )
            parts.push_back( entity );
        if ( bodyMaybe )
            CollectParts( scene, entity, parts );
        if ( parts.empty() )
            return false;
        // A body of meshes alone stands still; a moving one leaves them out.
        const bool meshesAlone = ranges::all_of( parts, isMesh );
        JPH::EMotionType motion = JPH::EMotionType::Static;
        const Collision collision = CollisionOf( scene, entity );
        const bool trigger = collision.mTrigger;
        if ( bodyMaybe and not meshesAlone )
            motion = bodyMaybe->mKinematic or trigger ? JPH::EMotionType::Kinematic : JPH::EMotionType::Dynamic;
        else if ( bodyMaybe and not trigger )
            LogError( "{}: a {} never moves: its rigid_body is not heard - a convex_collider moves",
                      Describe( scene, entity ), nameOf( parts.front() ) );

        JPH::StaticCompoundShapeSettings compound;
        opt<JPH::RefConst<JPH::Shape>> single;
        u32 used = 0;
        bool waiting = false;
        for ( const Entity part : parts )
        {
            if ( motion != JPH::EMotionType::Static and isMesh( part ) )
            {
                LogError( "{}: a {} never moves: left out of {}'s body - a convex_collider moves",
                          Describe( scene, part ), nameOf( part ), Describe( scene, entity ) );
                continue;
            }
            auto shapeMaybe = TryShape( part, WorldScale( scene, part ) );
            if ( not shapeMaybe )
            {
                if ( part == entity )
                    return unexpected( std::move( shapeMaybe.error() ) );
                LogError( "{}: {}", Describe( scene, part ), shapeMaybe.error() );
                continue;
            }
            if ( not *shapeMaybe )
            {
                waiting = true;
                continue;
            }
            const Pose placed = PoseOf( PlacementIn( scene, entity, part ) );
            compound.AddShape( ToJolt( placed.mPosition ), ToJolt( placed.mRotation ), **shapeMaybe );
            if ( part == entity )
                single = *shapeMaybe;
            ++used;
        }
        // Whole or not yet: a body is made when every part's model is in.
        if ( waiting or used == 0 )
            return false;
        for ( const Entity part : parts )
        {
            mPartOf[part] = entity;
            if ( part != entity and scene.Has<Collision>( part ) )
                LogWarning(
                    "{}: collision is not heard on a part of a body: it goes on {}, whose body it is - or with a "
                    "rigid_body of its own",
                    Describe( scene, part ), Describe( scene, entity ) );
        }
        JPH::RefConst<JPH::Shape> shape;
        if ( used == 1 and single )
            shape = *single;
        else
        {
            const JPH::ShapeSettings::ShapeResult madeCompound = compound.Create();
            if ( madeCompound.HasError() )
                return unexpected( string( madeCompound.GetError().c_str() ) );
            shape = madeCompound.Get();
        }

        if ( const auto vehicleMaybe = scene.TryGet<Vehicle>( entity );
             vehicleMaybe and vehicleMaybe->mMassOffset != vec3( 0.0f ) )
        {
            const JPH::ShapeSettings::ShapeResult offset =
                JPH::OffsetCenterOfMassShapeSettings( ToJolt( vehicleMaybe->mMassOffset ), shape ).Create();
            if ( offset.HasError() )
                return unexpected( string( offset.GetError().c_str() ) );
            shape = offset.Get();
        }

        JPH::BodyCreationSettings settings(
            shape, JPH::RVec3( ToJolt( pose.mPosition ) ), ToJolt( pose.mRotation ), motion,
            LayerOf( entity, trigger                              ? LayerKind::Trigger
                             : motion == JPH::EMotionType::Static ? LayerKind::Static
                                                                  : LayerKind::Moving ) );
        settings.mFriction = collision.mFriction;
        settings.mRestitution = collision.mRestitution;
        settings.mUserData = UserDataOf( entity );
        settings.mCollisionGroup = JPH::CollisionGroup( mPairs, static_cast<JPH::uint32>( UserDataOf( entity ) ), 0 );
        if ( bodyMaybe )
        {
            settings.mFriction = bodyMaybe->mFriction;
            settings.mRestitution = bodyMaybe->mRestitution;
            settings.mLinearDamping = bodyMaybe->mLinearDamping;
            settings.mAngularDamping = bodyMaybe->mAngularDamping;
            settings.mGravityFactor = bodyMaybe->mGravityScale;
            if ( motion == JPH::EMotionType::Dynamic )
            {
                if ( bodyMaybe->mMass <= 0.0f )
                    return unexpected( "rigid_body.mass: above 0"s );
                settings.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
                settings.mMassPropertiesOverride.mMass = bodyMaybe->mMass;
            }
        }

        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        const auto kept = mKeptIds.find( entity );
        JPH::Body* body =
            kept != mKeptIds.end() ? bodies.CreateBodyWithID( kept->second, settings ) : bodies.CreateBody( settings );
        if ( body == nullptr )
            return unexpected( "no room for another body, or its id is taken"s );
        bodies.AddBody( body->GetID(), motion == JPH::EMotionType::Static ? JPH::EActivation::DontActivate
                                                                          : JPH::EActivation::Activate );
        mBodies[entity] = body->GetID();
        return true;
    }

    void MakeCharacter( Entity entity, const CharacterController& controller )
    {
        const Scene& scene = mWorld.GetScene();
        const Pose pose = PoseOf( ComputeWorldMatrix( scene, entity ) );
        auto shapeMaybe = TryCapsule( controller.mRadius, controller.mHeight, controller.mHeight * 0.5f );
        if ( not shapeMaybe or shapeMaybe->HasError() )
        {
            LogError( "{}: character_controller: {}", Describe( scene, entity ),
                      shapeMaybe ? string( shapeMaybe->GetError().c_str() ) : shapeMaybe.error() );
            return;
        }
        JPH::CharacterVirtualSettings settings;
        settings.mShape = shapeMaybe->Get();
        settings.mMaxSlopeAngle = controller.mMaxSlope;
        settings.mMass = controller.mMass;
        settings.mUp = JPH::Vec3::sAxisY();
        // What touches its lower round end is ground; the side, wall.
        settings.mSupportingVolume = JPH::Plane( JPH::Vec3::sAxisY(), -controller.mRadius );
        // Upright whatever the transform says: a character does not tip over.
        mCharacters[entity] = new JPH::CharacterVirtual( &settings, JPH::RVec3( ToJolt( pose.mPosition ) ),
                                                         JPH::Quat::sIdentity(), UserDataOf( entity ), &mSystem );
        mStepHeights[entity] = controller.mStepHeight;
        if ( CollisionOf( scene, entity ).mTrigger )
            LogError( "{}: a character_controller is no trigger: collision.trigger is not heard",
                      Describe( scene, entity ) );
    }

    // A transform set from outside - a script, the editor - moves the body
    // there at once; a kinematic one goes there in its next step.
    void Teleport( Entity entity ) { Teleport( entity, entity ); }

    // `moved`: the entity whose transform was set, which `entity` is or is
    // under. A part moved within its body makes the body again; one moved
    // with it is where it was in it.
    void Teleport( Entity entity, Entity moved )
    {
        if ( mDirtySet.contains( entity ) )
            return;
        const Scene& scene = mWorld.GetScene();
        if ( const auto part = mPartOf.find( entity ); part != mPartOf.end() and part->second != entity )
        {
            if ( part->second != moved and not IsAncestor( scene, moved, part->second ) )
                MarkDirty( part->second );
        }
        const Pose pose = PoseOf( ComputeWorldMatrix( scene, entity ) );
        if ( const auto found = mBodies.find( entity ); found != mBodies.end() )
        {
            JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
            if ( bodies.GetMotionType( found->second ) != JPH::EMotionType::Kinematic )
                bodies.SetPositionAndRotation( found->second, JPH::RVec3( ToJolt( pose.mPosition ) ),
                                               ToJolt( pose.mRotation ), JPH::EActivation::Activate );
        }
        if ( const auto found = mCharacters.find( entity ); found != mCharacters.end() )
            found->second->SetPosition( JPH::RVec3( ToJolt( pose.mPosition ) ) );
        // The children's bodies are where their parent took them.
        for ( const Entity child : ChildrenOf( scene, entity ) )
            Teleport( child, moved );
    }

    opt<JPH::BodyID> TryMovingBody( Entity entity )
    {
        BuildAsked( entity );
        const auto found = mBodies.find( entity );
        if ( found == mBodies.end() or
             mSystem.GetBodyInterface().GetMotionType( found->second ) == JPH::EMotionType::Static )
            return nullopt;
        return found->second;
    }

    void Step( f32 dt )
    {
        BUBBLE_PROFILE_ZONE_NAMED( "Physics" );
        // Meshes whose models came in - or failed, which is said once.
        vector<Entity> failed;
        for ( const auto& [entity, modelRef] : mWaiting )
            if ( modelRef.State() == AssetState::Ready )
                MarkDirty( entity );
            else if ( modelRef.State() == AssetState::Failed )
            {
                LogError( "{}: collider: {}", Describe( mWorld.GetScene(), entity ), modelRef.Entry().Error() );
                failed.push_back( entity );
            }
        for ( const Entity entity : failed )
        {
            mWaiting.erase( entity );
            mAwaited.erase( entity );
        }
        BuildDirty();

        Scene& scene = mWorld.GetScene();
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        // Kinematic bodies go where their transforms are, carrying what they
        // touch on the way.
        for ( const Entity entity : scene.EntitiesWith<RigidBody>() )
            if ( const auto found = mBodies.find( entity );
                 found != mBodies.end() and bodies.GetMotionType( found->second ) == JPH::EMotionType::Kinematic )
            {
                const Pose pose = PoseOf( ComputeWorldMatrix( scene, entity ) );
                bodies.MoveKinematic( found->second, JPH::RVec3( ToJolt( pose.mPosition ) ), ToJolt( pose.mRotation ),
                                      dt );
            }

        // Characters on what the bodies were at the step's start.
        for ( const Entity entity : scene.EntitiesWith<CharacterController>() )
            if ( const auto found = mCharacters.find( entity ); found != mCharacters.end() )
            {
                const JPH::ObjectLayer layer = LayerOf( entity, LayerKind::Moving );
                BodiesApart ownBones;
                for ( const auto& [figure, ragdoll] : mRagdolls )
                    if ( not ragdoll.mBodies.empty() and IsUnder( figure, entity ) )
                        ownBones.mBodies.insert( ownBones.mBodies.end(), ragdoll.mBodies.begin(),
                                                 ragdoll.mBodies.end() );
                if ( scene.Get<CharacterController>( entity ).mKinematic )
                {
                    found->second->RefreshContacts( mSystem.GetDefaultBroadPhaseLayerFilter( layer ),
                                                    mSystem.GetDefaultLayerFilter( layer ), ownBones,
                                                    JPH::ShapeFilter(), mTempAllocator );
                    continue;
                }
                JPH::CharacterVirtual::ExtendedUpdateSettings settings;
                settings.mWalkStairsStepUp = JPH::Vec3( 0.0f, mStepHeights[entity], 0.0f );
                found->second->ExtendedUpdate(
                    dt, mSystem.GetGravity(), settings, mSystem.GetDefaultBroadPhaseLayerFilter( layer ),
                    mSystem.GetDefaultLayerFilter( layer ), ownBones, JPH::ShapeFilter(), mTempAllocator );
            }

        for ( auto& [entity, ragdoll] : mRagdolls )
        {
            ragdoll.mBefore.clear();
            for ( const JPH::BodyID bone : ragdoll.mBodies )
                ragdoll.mBefore.push_back( PoseOfBody( bone ) );
        }
        SteerVehicles();
        Float( dt );
        (void)mContacts.Take();
        JPH::EPhysicsUpdateError error = JPH::EPhysicsUpdateError::None;
        if ( mSystem.GetNumActiveBodies( JPH::EBodyType::RigidBody ) < cBodiesForPool )
            error = mSystem.Update( dt, 1, &mTempAllocator, &mJobs );
        else
            mPoolJobs.Run( [&] { error = mSystem.Update( dt, 1, &mTempAllocator, &mPoolJobs ); } );
        if ( error != JPH::EPhysicsUpdateError::None )
            LogWarning( "physics: the step ran out of room ({}): raise the limits", static_cast<u32>( error ) );

        Break( dt );
        WriteBack();
        PlaceWheels();
        TellContacts();
        TellTriggers();
    }

    JPH::ObjectLayer LayerOf( Entity entity, LayerKind kind )
    {
        return mGroups.LayerOf( CollisionOf( mWorld.GetScene(), entity ), kind );
    }

    // ---- triggers ----------------------------------------------------------------

    // Who is in the trigger now, each once, by their numbers: Jolt finds them
    // in an order a snapshot does not keep.
    vector<Entity> InTrigger( Entity entity, const JPH::Body& body )
    {
        const Scene& scene = mWorld.GetScene();
        const JPH::BodyLockInterface& locks = mSystem.GetBodyLockInterfaceNoLock();
        const TriggerLayers layers( mGroups, body.GetObjectLayer() );
        const JPH::Shape& shape = *body.GetShape();
        const JPH::Mat44 placed = body.GetCenterOfMassTransform().ToMat44();
        const JPH::Vec3 whole = JPH::Vec3::sReplicate( 1.0f );
        vector<Entity> inside;
        const auto found = [&]( Entity other ) {
            if ( scene.Alive( other ) and other != entity and not IsAncestor( scene, other, entity ) and
                 not ranges::contains( inside, other ) )
                inside.push_back( other );
        };

        JPH::AllHitCollisionCollector<JPH::CollideShapeCollector> bodies;
        mSystem.GetNarrowPhaseQuery().CollideShape( &shape, whole, body.GetCenterOfMassTransform(), {},
                                                    JPH::RVec3::sZero(), bodies, {}, layers );
        for ( const JPH::CollideShapeResult& hit : bodies.mHits )
            if ( const JPH::Body* other = locks.TryGetBody( hit.mBodyID2 ) )
                found( EntityOf( other->GetUserData() ) );

        // Characters are no bodies of Jolt's: each asked in turn.
        const JPH::AABox bounds = shape.GetWorldSpaceBounds( placed, whole );
        for ( const auto& [other, character] : mCharacters )
        {
            const JPH::Mat44 stands = character->GetCenterOfMassTransform().ToMat44();
            if ( not layers.ShouldCollide( LayerOf( other, LayerKind::Moving ) ) or
                 not bounds.Overlaps( character->GetShape()->GetWorldSpaceBounds( stands, whole ) ) )
                continue;
            JPH::AnyHitCollisionCollector<JPH::CollideShapeCollector> touched;
            JPH::CollisionDispatch::sCollideShapeVsShape( &shape, character->GetShape(), whole, whole, placed, stands,
                                                          {}, {}, {}, touched );
            if ( touched.HadHit() )
                found( other );
        }
        ranges::sort( inside, {}, &UserDataOf );
        return inside;
    }

    // Who came into each trigger in the step and who left, to its script and
    // to theirs. One that is gone is told of as an entity no more alive.
    void TellTriggers()
    {
        const Scene& scene = mWorld.GetScene();
        const auto tell = [&]( Entity to, Name callback, Entity other ) {
            if ( scene.Alive( to ) )
                mWorld.GetEvents().Emit( ScriptCall{ to, callback, { other } } );
        };
        const auto tellBoth = [&]( Entity trigger, Name callback, Entity other ) {
            tell( trigger, callback, other );
            tell( other, callback, trigger );
        };
        vector<Entity> triggers;
        for ( const Entity entity : scene.EntitiesWith<Collision>() )
            if ( scene.Get<Collision>( entity ).mTrigger and mBodies.contains( entity ) )
                triggers.push_back( entity );
        ranges::sort( triggers, {}, &UserDataOf );

        // A trigger that is none any more lets everyone out.
        vector<Entity> ended;
        for ( const auto& [trigger, inside] : mInside )
            if ( not ranges::binary_search( triggers, UserDataOf( trigger ), {}, &UserDataOf ) )
                ended.push_back( trigger );
        ranges::sort( ended, {}, &UserDataOf );
        for ( const Entity trigger : ended )
        {
            for ( const Entity other : mInside.at( trigger ) )
                tellBoth( trigger, "on_trigger_exit"_n, other );
            mInside.erase( trigger );
        }

        for ( const Entity trigger : triggers )
        {
            const JPH::Body* body = mSystem.GetBodyLockInterfaceNoLock().TryGetBody( mBodies.at( trigger ) );
            if ( body == nullptr )
                continue;
            vector<Entity> now = InTrigger( trigger, *body );
            const vector<Entity> before = std::exchange( mInside[trigger], now );
            for ( const Entity other : before )
                if ( not ranges::binary_search( now, UserDataOf( other ), {}, &UserDataOf ) )
                    tellBoth( trigger, "on_trigger_exit"_n, other );
            for ( const Entity other : now )
                if ( not ranges::binary_search( before, UserDataOf( other ), {}, &UserDataOf ) )
                    tellBoth( trigger, "on_trigger_enter"_n, other );
        }
    }

    // What the step moved, into the entities' transforms - written as data
    // is, not set: nobody needs telling, and the bodies are where it says.
    void WriteBack()
    {
        Scene& scene = mWorld.GetScene();
        JPH::BodyInterface& bodies = mSystem.GetBodyInterface();
        for ( const Entity entity : scene.EntitiesWith<RigidBody>() )
        {
            const auto found = mBodies.find( entity );
            const auto transformMaybe = scene.TryGet<Transform>( entity );
            if ( found == mBodies.end() or not transformMaybe or
                 bodies.GetMotionType( found->second ) != JPH::EMotionType::Dynamic )
                continue;
            JPH::RVec3 position;
            JPH::Quat rotation;
            bodies.GetPositionAndRotation( found->second, position, rotation );
            Place( entity, *transformMaybe, FromJolt( JPH::Vec3( position ) ), FromJolt( rotation ), true );
        }
        for ( const Entity entity : scene.EntitiesWith<CharacterController>() )
        {
            const auto found = mCharacters.find( entity );
            const auto transformMaybe = scene.TryGet<Transform>( entity );
            if ( found == mCharacters.end() or not transformMaybe or
                 scene.Get<CharacterController>( entity ).mKinematic )
                continue;
            Place( entity, *transformMaybe, FromJolt( JPH::Vec3( found->second->GetPosition() ) ), quat(), false );
        }
    }

    // A world pose into the entity's transform, relative to its parent.
    void Place( Entity entity, Transform& transform, vec3 position, const quat& rotation, bool turn )
    {
        const mat4 toLocal = glm::inverse( ParentMatrix( mWorld.GetScene(), entity ) );
        transform.mPosition = vec3( toLocal * vec4( position, 1.0f ) );
        if ( turn )
            transform.mRotation = AnglesOf( glm::normalize( glm::quat_cast( mat3( toLocal ) ) * rotation ) );
    }

    // The step's new contacts, to both entities' scripts: the other, where
    // they touched, and the other's surface there, facing the one told.
    void TellContacts()
    {
        const Scene& scene = mWorld.GetScene();
        for ( const Contact& contact : mContacts.Take() )
        {
            const Entity first = EntityOf( contact.mFirst );
            const Entity second = EntityOf( contact.mSecond );
            if ( not scene.Alive( first ) or not scene.Alive( second ) )
                continue;
            mWorld.GetEvents().Emit(
                ScriptCall{ first, "on_collision"_n, { second, contact.mPoint, -contact.mNormal } } );
            mWorld.GetEvents().Emit(
                ScriptCall{ second, "on_collision"_n, { first, contact.mPoint, contact.mNormal } } );
        }
    }

    World& mWorld;
    AssetRegistry& mAssets;
    // Jolt's allocator and types, before anything of Jolt is made.
    JoltStarted mJolt;
    // What the system is made with outlives it.
    BroadPhaseLayers mBroadPhaseLayers;
    LayerVsBroadPhase mLayerVsBroadPhase;
    CollisionGroups mGroups;
    LayerPairs mLayerPairs{ mGroups };
    ContactLog mContacts;
    JPH::TempAllocatorImpl mTempAllocator{ 16 * 1024 * 1024 };
    // A step of few bodies is over before other threads wake. Either gives
    // the same to the bit: what a replay repeats.
    static constexpr JPH::uint cBodiesForPool = 100;
    JPH::JobSystemSingleThreaded mJobs{ JPH::cMaxPhysicsJobs };
    PoolJobs mPoolJobs{ mWorld.GetApp().GetJobs() };
    JPH::PhysicsSystem mSystem;
    hmap<Entity, JPH::BodyID> mBodies;
    hmap<Entity, JPH::Ref<JPH::CharacterVirtual>> mCharacters;
    hmap<Entity, f32> mStepHeights;
    // Who was in each trigger after the last step.
    hmap<Entity, vector<Entity>> mInside;
    // Colliders whose models load.
    hmap<Entity, AssetRef<ModelAsset>> mWaiting;
    // What such a body was told meanwhile: it is made with it.
    struct Motion
    {
        vec3 mVelocity{ 0.0f };
        vec3 mAngular{ 0.0f };
    };
    hmap<Entity, Motion> mAwaited;
    TerrainWatch mTerrains;
    ScatterWatch mScatters;
    // The colliders that are parts of a body, and whose: a part's change or
    // end makes its body again.
    hmap<Entity, Entity> mPartOf;
    JPH::Ref<JointedPairs> mPairs = new JointedPairs();
    hmap<Entity, JointState> mJoints;
    hmap<Entity, VehicleState> mVehicles;
    hmap<Entity, RagdollState> mRagdolls;
    // Of ragdolls whose bones are not made yet.
    hmap<Entity, vector<RagdollPush>> mPushes;
    // From a snapshot being restored: the ids of ragdolls' bones' bodies.
    hmap<u64, JPH::BodyID> mKeptBones;
    // Each wheel's vehicle: a wheel gone finds it here.
    hmap<Entity, Entity> mWheelOf;
    bool mBuilding = false;
    // Joints and vehicles to make again, by KeyOf.
    vector<u64> mDirtyConstraints;
    hset<u64> mDirtyConstraintSet;
    // From a snapshot being restored: each joint's place in Jolt's order and
    // its rest on the connected body.
    hmap<u64, u32> mKeptOrder;
    hmap<Entity, JointFrame> mKeptFrames;
    vector<Entity> mDirty;
    hset<Entity> mDirtySet;
    // From a snapshot being restored: Jolt's state, the bodies' ids.
    opt<string> mRestoringState;
    hmap<Entity, JPH::BodyID> mKeptIds;
};

// ---- what scripts get ---------------------------------------------------------

PhysicsWorld& PhysicsOf( World& world )
{
    return world.Get<PhysicsWorld>();
}

[[noreturn]] void NoBody( World& world, Entity entity, string_view what )
{
    throw LuaError( format( "{}: {} with nothing to move - a collider is missing, or it stands still",
                            Describe( world.GetScene(), entity ), what ) );
}

// A hit as scripts have it: nil for none.
LuaValue ToLua( LuaState& lua, const opt<RayHit>& hitMaybe )
{
    if ( not hitMaybe )
        return LuaValue();
    LuaTable hit = lua.NewTable();
    hit["entity"] = hitMaybe->mEntity;
    hit["point"] = hitMaybe->mPoint;
    hit["normal"] = hitMaybe->mNormal;
    hit["distance"] = static_cast<f64>( hitMaybe->mDistance );
    return LuaValue( hit );
}

// The layers a script tells a query to miss: { "player", "bullet" }.
vector<Name> LayersOf( const opt<LuaTable>& ignoresMaybe, string_view what )
{
    vector<Name> layers;
    if ( not ignoresMaybe )
        return layers;
    for ( const auto& [key, value] : ignoresMaybe->Pairs() )
    {
        const auto textMaybe = value.TryAs<string>();
        const auto nameMaybe = textMaybe ? Name::TryFrom( *textMaybe ) : unexpected( value.Describe() );
        if ( not nameMaybe )
            throw LuaError( format( "{}: not a layer's name: {}", what, nameMaybe.error() ) );
        layers.push_back( *nameMaybe );
    }
    return layers;
}

void ScriptsOfPhysics( ScriptApi& api )
{
    api.ExtendComponent(
        Name::Declare( "rigid_body" ),
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            type.Property(
                    "velocity",
                    [&world]( ScriptComponent& self ) {
                        const auto velocityMaybe = PhysicsOf( world ).TryVelocity( self.mEntity );
                        if ( not velocityMaybe )
                            NoBody( world, self.mEntity, "rigid_body.velocity" );
                        return *velocityMaybe;
                    },
                    [&world]( ScriptComponent& self, vec3 velocity ) {
                        if ( not PhysicsOf( world ).TrySetVelocity( self.mEntity, velocity ) )
                            NoBody( world, self.mEntity, "rigid_body.velocity" );
                    } )
                .Property(
                    "angular_velocity",
                    [&world]( ScriptComponent& self ) {
                        const auto velocityMaybe = PhysicsOf( world ).TryAngularVelocity( self.mEntity );
                        if ( not velocityMaybe )
                            NoBody( world, self.mEntity, "rigid_body.angular_velocity" );
                        return *velocityMaybe;
                    },
                    [&world]( ScriptComponent& self, vec3 velocity ) {
                        if ( not PhysicsOf( world ).TrySetAngularVelocity( self.mEntity, velocity ) )
                            NoBody( world, self.mEntity, "rigid_body.angular_velocity" );
                    } )
                .Method( "apply_impulse",
                         [&world]( ScriptComponent& self, vec3 impulse ) {
                             if ( not PhysicsOf( world ).TryAddImpulse( self.mEntity, impulse ) )
                                 NoBody( world, self.mEntity, "rigid_body:apply_impulse" );
                         } )
                .Method( "add_force", [&world]( ScriptComponent& self, vec3 force ) {
                    if ( not PhysicsOf( world ).TryAddForce( self.mEntity, force ) )
                        NoBody( world, self.mEntity, "rigid_body:add_force" );
                } );
        },
        "    velocity: vector\n"
        "    angular_velocity: vector\n"
        "    function apply_impulse(self, impulse: vector): ()\n"
        "    function add_force(self, force: vector): ()\n" );

    api.ExtendComponent(
        Name::Declare( "character_controller" ),
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            const auto state = [&world]( Entity entity ) {
                const auto stateMaybe = PhysicsOf( world ).TryCharacter( entity );
                if ( not stateMaybe )
                    throw LuaError( format( "{}: character_controller not made - its shape is wrong",
                                            Describe( world.GetScene(), entity ) ) );
                return *stateMaybe;
            };
            type.Property(
                    "velocity", [state]( ScriptComponent& self ) { return state( self.mEntity ).mVelocity; },
                    [&world]( ScriptComponent& self, vec3 velocity ) {
                        (void)PhysicsOf( world ).TrySetCharacterVelocity( self.mEntity, velocity );
                    } )
                .Property( "on_ground", [state]( ScriptComponent& self ) { return state( self.mEntity ).mOnGround; } )
                .Property( "ground_normal",
                           [state]( ScriptComponent& self ) { return state( self.mEntity ).mGroundNormal; } )
                .Property( "ground_velocity",
                           [state]( ScriptComponent& self ) { return state( self.mEntity ).mGroundVelocity; } );
        },
        "    velocity: vector\n"
        "    on_ground: boolean\n"
        "    ground_normal: vector\n"
        "    ground_velocity: vector\n" );

    api.AddGlobals(
        []( LuaState& lua, World& world ) {
            LuaTable physics = lua.NewTable();
            physics["raycast"] = [&lua, &world]( vec3 from, vec3 to, opt<LuaTable> ignoresMaybe ) {
                const auto hitMaybe =
                    PhysicsOf( world ).TryRaycast( from, to, LayersOf( ignoresMaybe, "physics.raycast" ) );
                return ToLua( lua, hitMaybe );
            };
            physics["sphere_cast"] = [&lua, &world]( vec3 from, vec3 to, f32 radius, opt<LuaTable> ignoresMaybe ) {
                return ToLua( lua, PhysicsOf( world ).TrySphereCast(
                                       from, to, radius, LayersOf( ignoresMaybe, "physics.sphere_cast" ) ) );
            };
            physics["overlap_sphere"] = [&lua, &world]( vec3 centre, f32 radius, opt<LuaTable> ignoresMaybe ) {
                LuaTable touched = lua.NewTable();
                for ( const Entity entity : PhysicsOf( world ).OverlapSphere(
                          centre, radius, LayersOf( ignoresMaybe, "physics.overlap_sphere" ) ) )
                    touched.Append( lua.Value( entity ) );
                return touched;
            };
            physics["gravity"] = [&world]() { return PhysicsOf( world ).Gravity(); };
            lua.Globals()["physics"] = physics;
        },
        "declare physics: {\n"
        "    raycast: (from: vector, to: vector, ignores: { string }?) -> { entity: entity, point: vector, normal: "
        "vector, distance: number "
        "}?,\n"
        "    sphere_cast: (from: vector, to: vector, radius: number, ignores: { string }?) -> { entity: entity, "
        "point: vector, normal: vector, distance: number }?,\n"
        "    overlap_sphere: (centre: vector, radius: number, ignores: { string }?) -> { entity },\n"
        "    gravity: () -> vector,\n"
        "}\n" );

    api.AddCallback( "on_collision", "on_collision( self, other: entity, point: vector, normal: vector )" );
    api.AddCallback( "on_trigger_enter", "on_trigger_enter( self, other: entity )" );
    api.AddCallback( "on_trigger_exit", "on_trigger_exit( self, other: entity )" );

    api.ExtendComponent(
        Name::Declare( "joint" ),
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            type.Property( "broken", [&world]( ScriptComponent& self ) {
                return PhysicsOf( world ).TryJointBroken( self.mEntity ).value_or( false );
            } );
        },
        "    broken: boolean\n" );
    api.AddCallback( "on_joint_break", "on_joint_break( self )" );

    api.ExtendComponent(
        Name::Declare( "ragdoll" ),
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            type.Method( "push", [&world]( ScriptComponent& self, vec3 impulse, opt<vec3> pointMaybe ) {
                if ( not PhysicsOf( world ).TryPushRagdoll( self.mEntity, impulse, pointMaybe ) )
                    throw LuaError( format( "{}: ragdoll:push while it is not active",
                                            Describe( world.GetScene(), self.mEntity ) ) );
            } );
            // Off, it stands where its entity does.
            const auto lies = [&world]( Entity entity ) {
                return PhysicsOf( world ).TryRagdollLies( entity ).value_or(
                    RagdollLies{ .mPosition = vec3( ComputeWorldMatrix( world.GetScene(), entity )[3] ) } );
            };
            type.Property( "position", [lies]( ScriptComponent& self ) { return lies( self.mEntity ).mPosition; } )
                .Property( "velocity", [lies]( ScriptComponent& self ) { return lies( self.mEntity ).mVelocity; } )
                .Property( "facing_up", [lies]( ScriptComponent& self ) { return lies( self.mEntity ).mFacingUp; } );
        },
        "    function push(self, impulse: vector, point: vector?): ()\n"
        "    position: vector\n"
        "    velocity: vector\n"
        "    facing_up: boolean\n" );

    api.ExtendComponent(
        Name::Declare( "vehicle" ),
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            const auto gauges = [&world]( Entity entity ) {
                return PhysicsOf( world ).TryVehicle( entity ).value_or( VehicleGauges{} );
            };
            type.Property( "speed", [gauges]( ScriptComponent& self ) { return gauges( self.mEntity ).mSpeed; } )
                .Property( "rpm", [gauges]( ScriptComponent& self ) { return gauges( self.mEntity ).mRpm; } )
                .Property( "gear", [gauges]( ScriptComponent& self ) { return gauges( self.mEntity ).mGear; } );
        },
        "    speed: number\n"
        "    rpm: number\n"
        "    gear: number\n" );
}
}

ModuleType PhysicsModule( AssetRegistry& assets )
{
    return ModuleType{
        .mName = "physics",
        .mDescribe =
            []( Reflection& reflection, ComponentTypes& componentTypes ) {
                reflection.Type<BoxCollider>( "box_collider" )
                    .Note( "A box for physics, about the entity. With no rigid_body it stands still: floors, walls" )
                    .Field<&BoxCollider::mSize>( "size", { .mTooltip = "In meters, times the entity's scale" } );
                reflection.Type<SphereCollider>( "sphere_collider" )
                    .Note( "A sphere for physics; the largest of the entity's scales counts" )
                    .Field<&SphereCollider::mRadius>( "radius", { .mTooltip = "In meters, times the entity's scale" } );
                reflection.Type<CapsuleCollider>( "capsule_collider" )
                    .Note( "An upright capsule for physics, centered on the entity" )
                    .Field<&CapsuleCollider::mRadius>( "radius", { .mTooltip = "In meters, times the entity's scale" } )
                    .Field<&CapsuleCollider::mHeight>(
                        "height", { .mTooltip = "From end to end in meters, the round ends included" } );
                reflection.Type<ConvexCollider>( "convex_collider" )
                    .Note( "A model's points wrapped tight, for a body that moves: a barrel, a rock" )
                    .Field<&ConvexCollider::mModel>(
                        "model", { .mTooltip = "The model whose points it wraps", .mAssetKind = cModelKind.data() } );
                reflection.Type<MeshCollider>( "mesh_collider" )
                    .Note( "A model's own triangles, for what never moves: the level's ground" )
                    .Field<&MeshCollider::mModel>(
                        "model", { .mTooltip = "The model whose triangles it is", .mAssetKind = cModelKind.data() } );
                reflection.Type<Collision>( "collision" )
                    .Note( "How the entity's body meets others: its layer, what it passes through, whether it is a "
                           "trigger. On the entity whose body it is, not on a part of one" )
                    .Field<&Collision::mLayer>(
                        "layer", { .mTooltip = "Any name: player, bullet. Others ignore it by this name" } )
                    .Field<&Collision::mIgnores>(
                        "ignores",
                        { .mTooltip = "The layers it passes through; one of the two ignoring the other is enough" } )
                    .Field<&Collision::mTrigger>(
                        "trigger",
                        { .mTooltip = "Stops nothing, tells who is in it: on_trigger_enter, on_trigger_exit" } )
                    .Field<&Collision::mFriction>(
                        "friction", { .mMin = 0,
                                      .mMax = 1,
                                      .mFlags = FieldInfo::Slider,
                                      .mTooltip = "Of a body that stands still: a rigid_body has its own" } )
                    .Field<&Collision::mRestitution>( "restitution",
                                                      { .mMin = 0,
                                                        .mMax = 1,
                                                        .mFlags = FieldInfo::Slider,
                                                        .mTooltip = "How much it bounces things back. Of a body that "
                                                                    "stands still: a rigid_body has its own" } );
                reflection.Type<RigidBody>( "rigid_body" )
                    .Note( "Makes the colliders on the entity and under it one body that moves" )
                    .Field<&RigidBody::mMass>( "mass", { .mTooltip = "Kilograms" } )
                    .Field<&RigidBody::mFriction>( "friction", { .mMin = 0,
                                                                 .mMax = 1,
                                                                 .mFlags = FieldInfo::Slider,
                                                                 .mTooltip = "0 slides as on ice, 1 grips" } )
                    .Field<&RigidBody::mRestitution>( "restitution",
                                                      { .mMin = 0,
                                                        .mMax = 1,
                                                        .mFlags = FieldInfo::Slider,
                                                        .mTooltip = "0 does not bounce, 1 bounces back as fast" } )
                    .Field<&RigidBody::mLinearDamping>( "linear_damping",
                                                        { .mTooltip = "How fast it slows by itself; 0 never" } )
                    .Field<&RigidBody::mAngularDamping>(
                        "angular_damping", { .mTooltip = "How fast its turning slows by itself; 0 never" } )
                    .Field<&RigidBody::mGravityScale>( "gravity_scale",
                                                       { .mTooltip = "How many times gravity pulls it; 0 floats" } )
                    .Field<&RigidBody::mBuoyancy>(
                        "buoyancy", { .mMin = 0,
                                      .mMax = 100,
                                      .mTooltip = "How a `water` bears it when it is all under, in shares of its "
                                                  "weight: 1 hangs where it is, 1.6 floats like wood, 0 sinks" } )
                    .Field<&RigidBody::mKinematic>(
                        "kinematic",
                        { .mTooltip =
                              "Moved by its transform alone, pushing what is in its way: a lift, a platform" } );
                reflection.Type<CharacterController>( "character_controller" )
                    .Note( "A character that walks, moved by the velocity its script sets; its origin is at its feet. "
                           "Gravity is the script's to add" )
                    .Field<&CharacterController::mRadius>( "radius", { .mTooltip = "Meters" } )
                    .Field<&CharacterController::mHeight>(
                        "height", { .mTooltip = "Meters, from its feet to the top of its head" } )
                    .Field<&CharacterController::mMaxSlope>( "max_slope",
                                                             { .mMin = 0,
                                                               .mMax = 90,
                                                               .mFlags = FieldInfo::Angle,
                                                               .mTooltip = "The steepest ground it stands on" } )
                    .Field<&CharacterController::mStepHeight>( "step_height",
                                                               { .mTooltip = "Meters: the highest step it climbs" } )
                    .Field<&CharacterController::mMass>( "mass",
                                                         { .mTooltip = "Kilograms it presses with on a body it stands "
                                                                       "on; keep it within about ten times theirs" } )
                    .Field<&CharacterController::mKinematic>(
                        "kinematic", { .mTooltip = "Moved by its transform, through anything, instead of by its "
                                                   "velocity; it still knows the ground" } );
                reflection.Type<Vehicle>( "vehicle" )
                    .Note( "A body on wheels: the entities under it with a vehicle_wheel. It drives down -Z" )
                    .Field<&Vehicle::mEngineTorque>( "engine_torque",
                                                     { .mTooltip = "Newton-meters at the engine: how hard it pulls" } )
                    .Field<&Vehicle::mMaxRpm>(
                        "max_rpm",
                        { .mTooltip = "How fast the engine turns at most: higher goes faster in each gear" } )
                    .Field<&Vehicle::mMassOffset>(
                        "mass_offset", { .mTooltip = "Where its weight is, from its origin: lower rolls over less" } )
                    .Field<&Vehicle::mMaxTilt>( "max_tilt",
                                                { .mMin = 0,
                                                  .mMax = 180,
                                                  .mFlags = FieldInfo::Angle,
                                                  .mTooltip = "How far it leans at most; 180 lets it overturn" } )
                    .Field<&Vehicle::mThrottle>(
                        "throttle", { .mMin = -1,
                                      .mMax = 1,
                                      .mFlags = FieldInfo::Slider,
                                      .mTooltip = "The driver's, for a script to set: -1 back, 1 forward" } )
                    .Field<&Vehicle::mSteer>( "steer",
                                              { .mMin = -1,
                                                .mMax = 1,
                                                .mFlags = FieldInfo::Slider,
                                                .mTooltip = "The driver's, for a script to set: -1 left, 1 right" } )
                    .Field<&Vehicle::mBrake>( "brake", { .mMin = 0,
                                                         .mMax = 1,
                                                         .mFlags = FieldInfo::Slider,
                                                         .mTooltip = "The driver's, for a script to set: 0 to 1" } )
                    .Field<&Vehicle::mHandbrake>( "handbrake",
                                                  { .mMin = 0,
                                                    .mMax = 1,
                                                    .mFlags = FieldInfo::Slider,
                                                    .mTooltip = "The driver's, for a script to set: 0 to 1" } );
                reflection.Type<VehicleWheel>( "vehicle_wheel" )
                    .Note( "A wheel of the vehicle above it, where the entity is with the suspension hanging; the "
                           "entity's children turn with it" )
                    .Field<&VehicleWheel::mRadius>( "radius", { .mTooltip = "Meters" } )
                    .Field<&VehicleWheel::mWidth>( "width", { .mTooltip = "Meters" } )
                    .Field<&VehicleWheel::mSuspension>( "suspension",
                                                        { .mTooltip = "Meters it rises from where it is placed" } )
                    .Field<&VehicleWheel::mStiffness>(
                        "stiffness",
                        { .mTooltip = "How many times a second the suspension springs: higher is harder" } )
                    .Field<&VehicleWheel::mDamping>(
                        "damping", { .mMin = 0,
                                     .mMax = 2,
                                     .mFlags = FieldInfo::Slider,
                                     .mTooltip = "How soon the suspension settles: 1 with no swinging" } )
                    .Field<&VehicleWheel::mMaxSteer>( "max_steer",
                                                      { .mMin = 0,
                                                        .mMax = 80,
                                                        .mFlags = FieldInfo::Angle,
                                                        .mTooltip = "How far it turns; 0 does not steer" } )
                    .Field<&VehicleWheel::mDrive>( "drive", { .mTooltip = "The engine turns it" } )
                    .Field<&VehicleWheel::mHandbrake>( "handbrake", { .mTooltip = "The hand brake holds it" } )
                    .Field<&VehicleWheel::mBrakeTorque>( "brake_torque",
                                                         { .mTooltip = "Newton-meters its brake holds with" } )
                    .Field<&VehicleWheel::mGrip>( "grip",
                                                  { .mMin = 0,
                                                    .mMax = 3,
                                                    .mFlags = FieldInfo::Slider,
                                                    .mTooltip = "The tyre's friction: 1 a road car's, less drifts" } );
                reflection.Type<Ragdoll>( "ragdoll" )
                    .Note( "Lets a skinned model's bones fall as bodies while it is active" )
                    .Field<&Ragdoll::mActive>( "active", { .mTooltip = "On, the bones fall as bodies" } )
                    .Field<&Ragdoll::mMass>( "mass", { .mTooltip = "Kilograms, shared among the bones" } )
                    .Field<&Ragdoll::mThickness>( "thickness",
                                                  { .mMin = 0.05f,
                                                    .mMax = 0.6f,
                                                    .mFlags = FieldInfo::Slider,
                                                    .mTooltip = "A bone's radius as a share of its length" } )
                    .Field<&Ragdoll::mMinBone>( "min_bone",
                                                { .mTooltip = "Meters: a shorter bone rides on the one above" } )
                    .Field<&Ragdoll::mSwing>( "swing",
                                              { .mMin = 0,
                                                .mMax = 180,
                                                .mFlags = FieldInfo::Angle,
                                                .mTooltip = "A bone of a name it does not know: how far it swings" } )
                    .Field<&Ragdoll::mTwist>( "twist",
                                              { .mMin = 0,
                                                .mMax = 180,
                                                .mFlags = FieldInfo::Angle,
                                                .mTooltip = "A bone of a name it does not know: how far it twists" } )
                    .Field<&Ragdoll::mStiffness>(
                        "stiffness", { .mMin = 0,
                                       .mMax = 2,
                                       .mFlags = FieldInfo::Slider,
                                       .mTooltip = "How hard the joints pull back to the pose it fell from: 0 limp, 1 "
                                                   "as a man holds himself. Let down over time, the body settles" } );
                reflection.Type<Joint>( "joint" )
                    .Note( "Holds the entity's body to another's, or to the world: a door, a rope, a shoulder" )
                    .Field<&Joint::mKind>(
                        "kind", { .mTooltip = "fixed welds; hinge turns about the axis; slider goes along it; distance "
                                              "keeps two points apart; swing_twist is a shoulder",
                                  .mChoices = "fixed,hinge,slider,distance,swing_twist" } )
                    .Field<&Joint::mConnected>(
                        "connected", { .mTooltip = "What it holds the entity to; none: the world where it is" } )
                    .Field<&Joint::mAnchor>( "anchor", { .mTooltip = "Where, in the entity's own space" } )
                    .Field<&Joint::mAxis>(
                        "axis",
                        { .mTooltip = "A hinge's axis, a slider's line, a twist's axis, in the entity's own space" } )
                    .Field<&Joint::mConnectedAnchor>(
                        "connected_anchor", { .mTooltip = "distance: the other end, in the connected entity's space" } )
                    .Field<&Joint::mMin>(
                        "min", { .mTooltip = "The lower limit, from how it stood when made: radians or meters, 0 at "
                                             "most. Equal to max: no limits. distance: the shortest" } )
                    .Field<&Joint::mMax>( "max",
                                          { .mTooltip = "The upper limit, from how it stood when made: radians or "
                                                        "meters. distance: the longest; both 0: as far as it is" } )
                    .Field<&Joint::mSwing>( "swing", { .mMin = 0,
                                                       .mMax = 180,
                                                       .mFlags = FieldInfo::Angle,
                                                       .mTooltip = "swing_twist: how far it swings off its axis" } )
                    .Field<&Joint::mSpring>( "spring",
                                             { .mTooltip = "How many times a second a limit springs back; 0 rigid" } )
                    .Field<&Joint::mDamping>(
                        "damping", { .mMin = 0,
                                     .mMax = 2,
                                     .mFlags = FieldInfo::Slider,
                                     .mTooltip = "How soon the spring settles: 0 never, 1 with no swinging" } )
                    .Field<&Joint::mMotor>(
                        "motor",
                        { .mTooltip =
                              "velocity turns or moves at the target, position holds the target; off lets it go free",
                          .mChoices = "off,velocity,position" } )
                    .Field<&Joint::mTarget>(
                        "target",
                        { .mTooltip =
                              "Radians or meters: a second for a velocity motor, from the rest for a position one" } )
                    .Field<&Joint::mMaxForce>(
                        "max_force",
                        { .mTooltip = "The most the motor pushes with: newtons, or newton-meters when it turns" } )
                    .Field<&Joint::mBreakForce>(
                        "break_force",
                        { .mTooltip = "Newtons it bears before it breaks, calling on_joint_break; 0 never breaks" } )
                    .Field<&Joint::mCollide>(
                        "collide", { .mTooltip = "Whether the two bodies it holds collide with each other" } );
                componentTypes.Add<BoxCollider>( "colliders" );
                componentTypes.Add<SphereCollider>( "colliders" );
                componentTypes.Add<CapsuleCollider>( "colliders" );
                componentTypes.Add<ConvexCollider>( "colliders" );
                componentTypes.Add<MeshCollider>( "colliders" );
                componentTypes.Add<Collision>( "colliders" );
                componentTypes.Add<RigidBody>( "physics" );
                componentTypes.Add<CharacterController>( "physics" );
                componentTypes.Add<Joint>( "physics" );
                componentTypes.Add<Ragdoll>( "physics" );
                componentTypes.Add<Vehicle>( "physics" );
                componentTypes.Add<VehicleWheel>( "physics" );
            },
        .mCreate = [&assets]( World& world ) -> Scope<Module> { return CreateScope<Physics>( world, assets ); },
        .mScripts = &ScriptsOfPhysics,
    };
}
}
