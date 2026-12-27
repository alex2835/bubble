#include "bubble/render/scatter.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/core/random.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/render/terrain.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
namespace
{
constexpr f32 cCellSide = 16.0f;

// The top of a model's triangles over each place, looked up by squares.
class Ground
{
public:
    Ground( const ModelAsset& model, const mat4& world )
    {
        for ( const ModelMesh& mesh : model.mMeshes )
        {
            if ( mesh.mLods.empty() )
                continue;
            const u32 base = static_cast<u32>( mCorners.size() );
            for ( const ModelVertex& vertex : mesh.mVertices )
                mCorners.push_back( vec3( world * vec4( vertex.mPosition, 1.0f ) ) );
            for ( const u32 index : mesh.mLods.front().mIndices )
                mIndices.push_back( base + index );
        }
        mIndices.resize( mIndices.size() / 3 * 3 );
        if ( mIndices.empty() )
            return;
        mLow = vec3( numeric_limits<f32>::max() );
        mHigh = vec3( -numeric_limits<f32>::max() );
        for ( const vec3& corner : mCorners )
        {
            mLow = glm::min( mLow, corner );
            mHigh = glm::max( mHigh, corner );
        }
        // About a triangle or two a square.
        const f32 across = max( { mHigh.x - mLow.x, mHigh.z - mLow.z, 0.01f } );
        const f32 wanted = sqrt( static_cast<f32>( mIndices.size() / 3 ) );
        mSide = across / clamp( ceil( wanted ), 1.0f, 512.0f );
        mColumns = static_cast<i32>( ( mHigh.x - mLow.x ) / mSide ) + 1;
        mRows = static_cast<i32>( ( mHigh.z - mLow.z ) / mSide ) + 1;
        mSquares.resize( static_cast<size_t>( mColumns ) * static_cast<size_t>( mRows ) );
        for ( u32 first = 0; first < mIndices.size(); first += 3 )
        {
            const vec3& a = mCorners[mIndices[first]];
            const vec3& b = mCorners[mIndices[first + 1]];
            const vec3& c = mCorners[mIndices[first + 2]];
            const ivec2 from = SquareOf( glm::min( vec2( a.x, a.z ), glm::min( vec2( b.x, b.z ), vec2( c.x, c.z ) ) ) );
            const ivec2 to = SquareOf( glm::max( vec2( a.x, a.z ), glm::max( vec2( b.x, b.z ), vec2( c.x, c.z ) ) ) );
            for ( i32 row = from.y; row <= to.y; ++row )
                for ( i32 column = from.x; column <= to.x; ++column )
                    mSquares[static_cast<size_t>( row ) * static_cast<size_t>( mColumns ) +
                             static_cast<size_t>( column )]
                        .push_back( first );
        }
    }

    bool Empty() const { return mIndices.empty(); }
    vec2 Low() const { return vec2( mLow.x, mLow.z ); }
    vec2 High() const { return vec2( mHigh.x, mHigh.z ); }

    // The height there and the way up from it, whichever way its triangle
    // turns.
    opt<pair<f32, vec3>> TryAt( vec2 place ) const
    {
        if ( place.x < mLow.x or place.y < mLow.z or place.x > mHigh.x or place.y > mHigh.z )
            return nullopt;
        const ivec2 square = SquareOf( place );
        opt<pair<f32, vec3>> topMaybe;
        for ( const u32 first : mSquares[static_cast<size_t>( square.y ) * static_cast<size_t>( mColumns ) +
                                         static_cast<size_t>( square.x )] )
        {
            const vec3& a = mCorners[mIndices[first]];
            const vec3 ab = mCorners[mIndices[first + 1]] - a;
            const vec3 ac = mCorners[mIndices[first + 2]] - a;
            const f32 area = ab.x * ac.z - ab.z * ac.x;
            // Seen from above it is a line.
            if ( abs( area ) < 1e-9f )
                continue;
            const vec2 to = place - vec2( a.x, a.z );
            const f32 u = ( to.x * ac.z - to.y * ac.x ) / area;
            const f32 v = ( ab.x * to.y - ab.z * to.x ) / area;
            if ( u < -1e-5f or v < -1e-5f or u + v > 1.00001f )
                continue;
            const f32 height = a.y + ab.y * u + ac.y * v;
            if ( topMaybe and topMaybe->first >= height )
                continue;
            const vec3 across = glm::normalize( glm::cross( ab, ac ) );
            topMaybe = pair<f32, vec3>{ height, across.y < 0.0f ? -across : across };
        }
        return topMaybe;
    }

private:
    ivec2 SquareOf( vec2 place ) const
    {
        const ivec2 square( ( place - vec2( mLow.x, mLow.z ) ) / mSide );
        return glm::clamp( square, ivec2( 0 ), ivec2( mColumns - 1, mRows - 1 ) );
    }

    vector<vec3> mCorners;
    vector<u32> mIndices;
    vec3 mLow{ 0.0f };
    vec3 mHigh{ 0.0f };
    f32 mSide = 1;
    i32 mColumns = 0;
    i32 mRows = 0;
    // Which triangles are over each.
    vector<vector<u32>> mSquares;
};

// The numbers of one square of a grid, for a seed.
Random NumbersOf( i32 seed, i32 x, i32 z )
{
    return Random( ( u64{ static_cast<u32>( x ) } << 32 ) | static_cast<u32>( z ), u64{ static_cast<u32>( seed ) } );
}

// 0 to 1, smooth, alike for places nearer than 1.
f32 Smooth( i32 seed, vec2 at )
{
    const vec2 cell = glm::floor( at );
    const vec2 f = at - cell;
    const vec2 s = f * f * ( 3.0f - 2.0f * f );
    const auto corner = [&]( i32 x, i32 z ) {
        return NumbersOf( seed, static_cast<i32>( cell.x ) + x, static_cast<i32>( cell.y ) + z ).Float();
    };
    return glm::mix( glm::mix( corner( 0, 0 ), corner( 1, 0 ), s.x ), glm::mix( corner( 0, 1 ), corner( 1, 1 ), s.x ),
                     s.y );
}
}

vector<Entity> ScatterWatch::Changed( const Scene& scene )
{
    vector<Entity> changed;
    for ( const Entity entity : scene.EntitiesWith<ScatterRuntime>() )
    {
        const Ref<const ScatterLayout>& now = scene.Get<ScatterRuntime>( entity ).mLayout;
        if ( Ref<const ScatterLayout>& seen = mSeen[entity]; seen != now )
        {
            seen = now;
            changed.push_back( entity );
        }
    }
    if ( mSeen.size() > scene.EntitiesWith<ScatterRuntime>().size() )
        erase_if( mSeen, [&]( const auto& at ) {
            const bool gone = not scene.Alive( at.first ) or not scene.Has<ScatterRuntime>( at.first );
            if ( gone )
                changed.push_back( at.first );
            return gone;
        } );
    ranges::sort( changed, {}, []( Entity entity ) { return static_cast<u32>( entity ); } );
    return changed;
}

namespace
{
ScatterLayout PlacesOn( const Scatter& scatter, const Ground& ground, const vector<OptRef<const ModelAsset>>& models )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Scatter: places" );
    ScatterLayout layout;
    if ( ground.Empty() or models.empty() or scatter.mDensity <= 0.0f )
        return layout;
    // One a square of a grid at most, somewhere in it: as many as asked,
    // none on top of another.
    const vec2 size = ground.High() - ground.Low();
    const f32 least = sqrt( size.x * size.y / static_cast<f32>( cMostPlaces ) );
    const f32 side = max( sqrt( 100.0f / scatter.mDensity ), least );
    const f32 leastUp = cos( scatter.mMaxSlope );
    const f32 patches = clamp( scatter.mPatches, 0.0f, 1.0f );
    const f32 patchSize = max( scatter.mPatchSize, 0.1f );

    // By where the square is in the world, so ground that grows keeps what
    // stood on it.
    const ivec2 first( glm::floor( ground.Low() / side ) );
    const ivec2 last( glm::floor( ground.High() / side ) );
    vector<pair<ivec2, ScatterPlace>> found;
    for ( i32 z = first.y; z <= last.y; ++z )
        for ( i32 x = first.x; x <= last.x; ++x )
        {
            // All its numbers drawn whatever comes of them: a field changed
            // changes nothing else.
            Random numbers = NumbersOf( scatter.mSeed, x, z );
            const f32 besideX = numbers.Range( 0.1f, 0.9f );
            const f32 besideZ = numbers.Range( 0.1f, 0.9f );
            const vec2 place = ( vec2( x, z ) + vec2( besideX, besideZ ) ) * side;
            const f32 kept = numbers.Float();
            const f32 turn = numbers.Range( 0.0f, 6.2831853f );
            const f32 grown = numbers.Float();
            const u32 model = numbers.Below( static_cast<u32>( models.size() ) );
            const f32 grove = glm::smoothstep( 0.5f, 0.62f, Smooth( scatter.mSeed + 7919, place / patchSize ) );
            if ( kept >= glm::mix( 1.0f, grove, patches ) )
                continue;
            const auto groundMaybe = ground.TryAt( place );
            if ( not groundMaybe or groundMaybe->second.y < leastUp )
                continue;
            const auto& [height, normal] = *groundMaybe;
            const f32 scale = glm::mix( scatter.mMinScale, scatter.mMaxScale, grown );
            if ( scale <= 0.0f )
                continue;
            const vec3 up =
                glm::normalize( glm::mix( vec3( 0.0f, 1.0f, 0.0f ), normal, clamp( scatter.mLean, 0.0f, 1.0f ) ) );
            const vec3 facing( sin( turn ), 0.0f, cos( turn ) );
            const vec3 right = glm::normalize( glm::cross( up, facing ) );
            const vec3 back = glm::cross( right, up );
            mat4 stands( 1.0f );
            stands[0] = vec4( right * scale, 0.0f );
            stands[1] = vec4( up * scale, 0.0f );
            stands[2] = vec4( back * scale, 0.0f );
            stands[3] = vec4( vec3( place.x, height, place.y ) - up * ( scatter.mSink * scale ), 1.0f );
            found.emplace_back( ivec2( glm::floor( place / cCellSide ) ),
                                ScatterPlace{ .mWorld = stands, .mScale = scale, .mModel = model } );
        }

    ranges::stable_sort( found, []( const auto& a, const auto& b ) {
        return pair<i32, i32>{ a.first.y, a.first.x } < pair<i32, i32>{ b.first.y, b.first.x };
    } );
    opt<ivec2> openMaybe;
    for ( const auto& [cell, place] : found )
    {
        const vec3 foot( place.mWorld[3] );
        if ( openMaybe != cell )
        {
            openMaybe = cell;
            layout.mCells.push_back( ScatterCell{
                .mMin = foot, .mMax = foot, .mFirst = static_cast<u32>( layout.mPlaces.size() ), .mCount = 0 } );
        }
        ScatterCell& open = layout.mCells.back();
        open.mMin = glm::min( open.mMin, foot );
        open.mMax = glm::max( open.mMax, foot );
        ++open.mCount;
        layout.mPlaces.push_back( place );
        if ( scatter.mTrunk > 0.0f )
            layout.mTrunks.emplace_back( vec4( foot, scatter.mTrunk * place.mScale ),
                                         max( models[place.mModel]->mMax.y * place.mScale, 0.1f ) );
    }
    return layout;
}
}

ScatterLayout PlacesOf( const Scatter& scatter,
                        const ModelAsset& ground,
                        const mat4& world,
                        const vector<OptRef<const ModelAsset>>& models )
{
    return PlacesOn( scatter, Ground( ground, world ), models );
}

namespace
{
class ScatterKeeper final : public Module
{
public:
    ScatterKeeper( World& world, AssetRegistry& assets ) : mWorld( world ), mAssets( assets )
    {
        const auto touch = [this]( Entity entity ) { Touch( entity ); };
        world.OnAdded<Scatter>( touch );
        for ( const Name field : { "models"_n, "density"_n, "min_scale"_n, "max_scale"_n, "patches"_n, "patch_size"_n,
                                   "max_slope"_n, "lean"_n, "sink"_n, "seed"_n, "trunk"_n, "layer"_n } )
            world.OnChanged<Scatter>( field, touch );
        world.OnRemoved<Scatter>( [this]( Entity entity ) {
            mHeld.erase( entity );
            mWorld.GetScene().Remove<ScatterRuntime>( entity );
        } );
        // What may be some scatter's ground, or stand between the two.
        const auto touchUnder = [this]( Entity entity ) {
            for ( auto& [at, held] : mHeld )
                if ( at == entity or ranges::contains( held.mOver, entity ) )
                    held.mTouched = true;
        };
        world.OnAdded<Model>( touchUnder );
        world.OnRemoved<Model>( touchUnder );
        world.OnChanged<Model>( "asset"_n, touchUnder );
        world.OnAdded<Terrain>( touchUnder );
        world.OnRemoved<Terrain>( touchUnder );
        world.OnChanged<Terrain>( "asset"_n, touchUnder );
        for ( const Name field : { "position"_n, "rotation"_n, "scale"_n } )
            world.OnChanged<Transform>( field, touchUnder );
        // Before a step's physics, and each frame for a world that has none.
        world.AddStep( Phase::Physics, [this]( f32 ) { Refresh(); } );
        world.AddStep( Phase::Animation, [this]( f32 ) { mWorld.AtStep( [this] { Refresh(); } ); } );
    }

private:
    struct Held
    {
        bool mTouched = true;
        // Itself and all it is under, its ground among them: what moves one of
        // them moves the ground.
        vector<Entity> mOver;
        AssetRef<ModelAsset> mGround;
        // What gives it, when it is a terrain.
        Ref<TerrainModels> mTerrain;
        vector<AssetRef<ModelAsset>> mModels;
        // Their versions when the places were made: a reload makes them anew.
        vector<u32> mSeen;
    };

    void Touch( Entity entity )
    {
        mHeld[entity].mTouched = true;
        Refresh();
    }

    void Refresh()
    {
        // In an order every run has.
        vector<Entity> due;
        for ( const auto& [entity, held] : mHeld )
            if ( held.mTouched or held.mOver != Over( entity ) or held.mSeen != VersionsOf( held ) or
                 ( held.mTerrain and held.mGround != GroundOf( held.mTerrain, entity ) ) )
                due.push_back( entity );
        ranges::sort( due, {}, []( Entity entity ) { return static_cast<u32>( entity ); } );
        for ( const Entity entity : due )
            Make( entity );
        mGrounds.clear();
    }

    // The model of the terrain `ground` that the scatter stands on: nothing
    // before it is made.
    AssetRef<ModelAsset> GroundOf( const Ref<TerrainModels>& terrain, Entity scatter )
    {
        return terrain->Ground( LayerOf( mWorld.GetScene().Get<Scatter>( scatter ).mLayer ) );
    }

    // The entity and all it is under.
    vector<Entity> Over( Entity entity ) const
    {
        const Scene& scene = mWorld.GetScene();
        vector<Entity> over;
        for ( Entity at = entity; scene.Alive( at ); at = ParentOf( scene, at ) )
            over.push_back( at );
        return over;
    }

    static vector<u32> VersionsOf( const Held& held )
    {
        vector<u32> versions;
        const auto add = [&]( const AssetRef<ModelAsset>& modelRef ) {
            // 0 for one that has not come: the first to come is version 0.
            const bool here = modelRef and modelRef.State() != AssetState::Loading;
            versions.push_back( here ? modelRef.Entry().Version() + 1 : 0u );
        };
        add( held.mGround );
        for ( const AssetRef<ModelAsset>& modelRef : held.mModels )
            add( modelRef );
        return versions;
    }

    void Make( Entity entity )
    {
        Scene& scene = mWorld.GetScene();
        Held& held = mHeld[entity];
        const Scatter& scatter = scene.Get<Scatter>( entity );
        held.mTouched = false;
        held.mOver = Over( entity );
        Entity ground = Entity::Null;
        for ( const Entity at : held.mOver )
            if ( const auto modelMaybe = scene.TryGet<Model>( at );
                 ground == Entity::Null and
                 ( ( modelMaybe and modelMaybe->mAsset ) or scene.Has<TerrainRuntime>( at ) ) )
                ground = at;
        const auto terrainMaybe = ground == Entity::Null ? nullopt : scene.TryGet<TerrainRuntime>( ground );
        held.mTerrain = terrainMaybe ? terrainMaybe->mModels : nullptr;
        held.mGround = ground == Entity::Null ? AssetRef<ModelAsset>()
                       : terrainMaybe         ? GroundOf( held.mTerrain, entity )
                                              : mAssets.Load<ModelAsset>( scene.Get<Model>( ground ).mAsset );
        vector<AssetRef<ModelAsset>> modelRefs;
        for ( const AssetId& modelId : scatter.mModels )
            if ( modelId )
                modelRefs.push_back( mAssets.Load<ModelAsset>( modelId ) );
        held.mModels = std::move( modelRefs );
        held.mSeen = VersionsOf( held );

        vector<OptRef<const ModelAsset>> models;
        ScatterLayout made;
        for ( const AssetRef<ModelAsset>& modelRef : held.mModels )
        {
            // All of them or none yet: another number of models is another
            // wood.
            if ( modelRef.State() == AssetState::Loading )
                return;
            const auto modelMaybe = modelRef.TryGet();
            if ( not modelMaybe )
            {
                LogError( "{}: scatter.models: {}", Describe( scene, entity ), modelRef.Entry().Error() );
                continue;
            }
            models.push_back( modelMaybe );
            made.mModels.push_back( modelRef );
            auto& materials = made.mMaterials.emplace_back();
            for ( const ModelMesh& mesh : modelMaybe->mMeshes )
                materials.push_back( mesh.mMaterialId ? mAssets.Load<MaterialAsset>( mesh.mMaterialId )
                                                      : AssetRef<MaterialAsset>() );
        }
        if ( held.mGround and held.mGround.State() == AssetState::Loading )
            return;
        const auto groundMaybe = held.mGround ? held.mGround.TryGet() : OptRef<const ModelAsset>();
        if ( groundMaybe )
        {
            // Many a scatter has the same one, and looking it over is the
            // longest part.
            auto& surface = mGrounds[pair<u32, i32>( static_cast<u32>( ground ), held.mTerrain ? scatter.mLayer : 0 )];
            if ( not surface )
                surface = CreateScope<Ground>( *groundMaybe, ComputeWorldMatrix( scene, ground ) );
            ScatterLayout places = PlacesOn( scatter, *surface, models );
            made.mPlaces = std::move( places.mPlaces );
            made.mCells = std::move( places.mCells );
            made.mTrunks = std::move( places.mTrunks );
        }
        scene.Add<ScatterRuntime>( entity,
                                   ScatterRuntime{ .mLayout = CreateRef<const ScatterLayout>( std::move( made ) ) } );
    }

    World& mWorld;
    AssetRegistry& mAssets;
    hmap<Entity, Held> mHeld;
    // The grounds of those being made, by entity and a terrain's layer: gone
    // once they are.
    map<pair<u32, i32>, Scope<Ground>> mGrounds;
};
}

void DescribeScatter( Reflection& reflection, ComponentTypes& componentTypes )
{
    reflection.Type<Scatter>( "scatter" )
        .Note( "Models strewn over the ground - a wood, stones, flowers -, thousands of them without an "
               "entity each. The ground is the entity's own model or terrain or, with none, the nearest parent's: "
               "give a field a child for each kind" )
        .Field<&Scatter::mModels>( "models",
                                   { .mTooltip = "Each place takes one of these", .mAssetKind = cModelKind.data() } )
        .Field<&Scatter::mDensity>( "density",
                                    { .mMin = 0,
                                      .mMax = 10000,
                                      .mTooltip = "How many on a hundred square meters: 1 - 3 is a wood, 50 flowers" } )
        .Field<&Scatter::mMinScale>( "min_scale",
                                     { .mMin = 0.01f, .mMax = 100, .mTooltip = "The smallest's size, 1 as its model" } )
        .Field<&Scatter::mMaxScale>( "max_scale",
                                     { .mMin = 0.01f, .mMax = 100, .mTooltip = "The largest's size, 1 as its model" } )
        .Field<&Scatter::mPatches>( "patches", { .mMin = 0,
                                                 .mMax = 1,
                                                 .mFlags = FieldInfo::Slider,
                                                 .mTooltip = "0 evenly all over, 1 in groves with nothing between" } )
        .Field<&Scatter::mPatchSize>( "patch_size",
                                      { .mMin = 0.1f, .mMax = 1000, .mTooltip = "Meters across a grove, about" } )
        .Field<&Scatter::mMaxSlope>(
            "max_slope",
            { .mMin = 0, .mMax = 90, .mFlags = FieldInfo::Angle, .mTooltip = "None stand on steeper ground" } )
        .Field<&Scatter::mLean>( "lean", { .mMin = 0,
                                           .mMax = 1,
                                           .mFlags = FieldInfo::Slider,
                                           .mTooltip = "0 upright, as trees grow; 1 square to the "
                                                       "ground, as stones lie" } )
        .Field<&Scatter::mSink>( "sink", { .mMin = -10,
                                           .mMax = 10,
                                           .mTooltip = "Meters into the ground: no gap under a tree on "
                                                       "a slope" } )
        .Field<&Scatter::mSeed>( "seed", { .mTooltip = "Another number places them otherwise" } )
        .Field<&Scatter::mDistance>(
            "distance", { .mMin = 1, .mMax = 5000, .mTooltip = "Meters from the camera they are seen to" } )
        .Field<&Scatter::mCastsShadows>( "casts_shadows", { .mTooltip = "Off for the small and many: grass, flowers" } )
        .Field<&Scatter::mImpostors>(
            "impostors", { .mTooltip = "Far off, a heavy model is a picture of itself: much cheaper. Off for one that "
                                       "glows or shines, which a picture does not" } )
        .Field<&Scatter::mTrunk>( "trunk", { .mMin = 0,
                                             .mMax = 100,
                                             .mTooltip = "The radius in meters of what nobody walks "
                                                         "through, as high as the model; 0 lets them" } )
        .Field<&Scatter::mLayer>( "layer", { .mMin = 0,
                                             .mMax = 4,
                                             .mTooltip = "On a terrain, only where this layer of it is painted, from "
                                                         "1; 0 all over" } );
    componentTypes.Add<Scatter>( "rendering" );
}

ModuleType ScatterModule( AssetRegistry& assets )
{
    return ModuleType{
        .mName = "scatter",
        .mDescribe = []( Reflection&, ComponentTypes& ) {},
        .mCreate = [&assets]( World& world ) -> Scope<Module> { return CreateScope<ScatterKeeper>( world, assets ); },
        .mInEditor = true,
    };
}
}
