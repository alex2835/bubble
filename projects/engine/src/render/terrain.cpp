#include "bubble/render/terrain.hpp"
#include "bubble/assets/shader_asset.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/gpu/shaders.hpp"
#include "bubble/scene/component_types.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
namespace
{
// How long a terrain has to stay as it is before what stands on it is made
// anew.
constexpr chrono::milliseconds cRest( 150 );

u32 PiecesAlong( const TerrainAsset& terrain )
{
    return ( terrain.mSide - 1 + cTerrainPieceSquares - 1 ) / cTerrainPieceSquares;
}

// Whether the points a piece is made of - one more each way, for its
// normals - are the same in both.
bool SamePiece( const TerrainAsset& a, const TerrainAsset& b, u32 column, u32 row )
{
    if ( a.mSide != b.mSide or a.mStep != b.mStep )
        return false;
    const auto first = []( u32 piece ) { return piece == 0 ? 0 : piece * cTerrainPieceSquares - 1; };
    const auto last = [&]( u32 piece ) { return min( ( piece + 1 ) * cTerrainPieceSquares + 1, a.mSide - 1 ); };
    const u32 from = first( column );
    const u32 count = last( column ) - from + 1;
    for ( u32 z = first( row ); z <= last( row ); ++z )
    {
        const size_t at = a.At( from, z );
        if ( not ranges::equal( span( a.mHeights ).subspan( at, count ), span( b.mHeights ).subspan( at, count ) ) )
            return false;
    }
    return true;
}

ModelVertex VertexAt( const TerrainAsset& terrain, u32 column, u32 row )
{
    // The middle of the point's texel in the map of the shares.
    return ModelVertex{ .mPosition = terrain.PointAt( column, row ),
                        .mNormal = terrain.NormalAt( column, row ),
                        .mUv = ( vec2( column, row ) + 0.5f ) / static_cast<f32>( terrain.mSide ) };
}

// How far the ground strays from itself drawn by every `stride`th point.
f32 ErrorOf( const TerrainAsset& terrain, uvec2 from, uvec2 squares, u32 stride )
{
    f32 worst = 0;
    const auto height = [&]( u32 x, u32 z ) { return terrain.mHeights[terrain.At( from.x + x, from.y + z )]; };
    for ( u32 z = 0; z < squares.y; z += stride )
        for ( u32 x = 0; x < squares.x; x += stride )
        {
            const f32 near = height( x, z );
            const f32 far = height( x + stride, z + stride );
            const f32 right = height( x + stride, z );
            const f32 front = height( x, z + stride );
            for ( u32 j = 0; j <= stride; ++j )
                for ( u32 i = 0; i <= stride; ++i )
                {
                    const f32 u = static_cast<f32>( i ) / static_cast<f32>( stride );
                    const f32 v = static_cast<f32>( j ) / static_cast<f32>( stride );
                    const f32 drawn = u < v ? near + ( front - near ) * v + ( far - front ) * u
                                            : near + ( right - near ) * u + ( far - right ) * v;
                    worst = max( worst, abs( drawn - height( x + i, z + j ) ) );
                }
        }
    return worst;
}

void Bound( ModelAsset& model )
{
    model.mMin = vec3( numeric_limits<f32>::max() );
    model.mMax = vec3( -numeric_limits<f32>::max() );
    for ( const ModelMesh& mesh : model.mMeshes )
        for ( const ModelVertex& vertex : mesh.mVertices )
        {
            model.mMin = glm::min( model.mMin, vertex.mPosition );
            model.mMax = glm::max( model.mMax, vertex.mPosition );
        }
}

TextureAsset MapOfShares( const TerrainAsset& terrain )
{
    TextureAsset map;
    map.mSrgb = false;
    TextureMip& whole = map.mMips.emplace_back();
    whole.mWidth = whole.mHeight = terrain.mSide;
    whole.mPixels.reserve( terrain.mShares.size() * cTerrainLayers );
    for ( const TerrainShares& shares : terrain.mShares )
        whole.mPixels.insert( whole.mPixels.end(), shares.begin(), shares.end() );
    while ( map.mMips.back().mWidth > 1 )
    {
        const TextureMip& above = map.mMips.back();
        TextureMip next;
        next.mWidth = next.mHeight = above.mWidth / 2;
        next.mPixels.reserve( size_t{ next.mWidth } * next.mHeight * cTerrainLayers );
        for ( u32 z = 0; z < next.mHeight; ++z )
            for ( u32 x = 0; x < next.mWidth; ++x )
                for ( u32 layer = 0; layer < cTerrainLayers; ++layer )
                {
                    const auto texel = [&]( u32 i, u32 j ) {
                        return u32{
                            above.mPixels[( size_t{ z * 2 + j } * above.mWidth + x * 2 + i ) * cTerrainLayers + layer]
                        };
                    };
                    next.mPixels.push_back(
                        static_cast<u8>( ( texel( 0, 0 ) + texel( 1, 0 ) + texel( 0, 1 ) + texel( 1, 1 ) + 2 ) / 4 ) );
                }
        map.mMips.push_back( std::move( next ) );
    }
    return map;
}
}

ModelAsset TerrainPiece( const TerrainAsset& terrain, u32 column, u32 row )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Terrain: piece" );
    const uvec2 from = uvec2( column, row ) * cTerrainPieceSquares;
    const uvec2 squares = glm::min( uvec2( cTerrainPieceSquares ), uvec2( terrain.mSide - 1 ) - from );
    ModelAsset model;
    ModelMesh& mesh = model.mMeshes.emplace_back();
    const u32 across = squares.x + 1;
    mesh.mVertices.reserve( size_t{ across } * ( squares.y + 1 ) + size_t{ squares.x + squares.y } * 2 );
    for ( u32 z = 0; z <= squares.y; ++z )
        for ( u32 x = 0; x <= squares.x; ++x )
            mesh.mVertices.push_back( VertexAt( terrain, from.x + x, from.y + z ) );
    const auto index = [&]( u32 x, u32 z ) { return z * across + x; };

    // Around it, the ground on its left.
    vector<uvec2> edge;
    for ( u32 x = 0; x < squares.x; ++x )
        edge.emplace_back( x, 0 );
    for ( u32 z = 0; z < squares.y; ++z )
        edge.emplace_back( squares.x, z );
    for ( u32 x = squares.x; x > 0; --x )
        edge.emplace_back( x, squares.y );
    for ( u32 z = squares.y; z > 0; --z )
        edge.emplace_back( 0, z );

    f32 worst = 0;
    const u32 hems = static_cast<u32>( mesh.mVertices.size() );
    for ( u32 stride = 1;
          squares.x % stride == 0 and squares.y % stride == 0 and stride * 4 <= max( min( squares.x, squares.y ), 4u );
          stride *= 2 )
    {
        ModelLod& lod = mesh.mLods.emplace_back();
        // Never less than a finer one, or the finer would never be chosen.
        worst = stride == 1 ? 0.0f : max( worst, ErrorOf( terrain, from, squares, stride ) );
        lod.mError = worst;
        for ( u32 z = 0; z < squares.y; z += stride )
            for ( u32 x = 0; x < squares.x; x += stride )
            {
                const u32 near = index( x, z );
                const u32 far = index( x + stride, z + stride );
                lod.mIndices.insert( lod.mIndices.end(),
                                     { near, index( x, z + stride ), far, near, far, index( x + stride, z ) } );
            }
        // A hem down from the edge: the piece beside it may be drawn by
        // fewer points, and a crack shows the hem.
        for ( u32 at = 0; at < edge.size(); at += stride )
        {
            const u32 next = ( at + stride ) % static_cast<u32>( edge.size() );
            const u32 a = index( edge[at].x, edge[at].y );
            const u32 b = index( edge[next].x, edge[next].y );
            lod.mIndices.insert( lod.mIndices.end(), { a, b, hems + next, a, hems + next, hems + at } );
        }
    }
    const f32 drop = worst * 1.5f + terrain.mStep * 0.1f;
    for ( const uvec2 at : edge )
    {
        ModelVertex hem = mesh.mVertices[index( at.x, at.y )];
        hem.mPosition.y -= drop;
        mesh.mVertices.push_back( hem );
    }
    Bound( model );
    return model;
}

ModelAsset TerrainGround( const TerrainAsset& terrain, u32 layer )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Terrain: ground" );
    ModelAsset model;
    ModelMesh& mesh = model.mMeshes.emplace_back();
    vector<u32>& indices = mesh.mLods.emplace_back().mIndices;
    for ( u32 z = 0; z < terrain.mSide; ++z )
        for ( u32 x = 0; x < terrain.mSide; ++x )
            mesh.mVertices.push_back( VertexAt( terrain, x, z ) );
    // How far over half its share is there, in 255ths; the whole ground all.
    const auto over = [&]( u32 vertex ) {
        return layer == 0 ? 1.0f : static_cast<f32>( terrain.mShares[vertex][layer - 1] ) - 127.5f;
    };
    // The part of a triangle where it is over: cut along the line where it
    // is half.
    const auto add = [&]( array<u32, 3> corners ) {
        const array<f32, 3> shares{ over( corners[0] ), over( corners[1] ), over( corners[2] ) };
        const i64 in = ranges::count_if( shares, []( f32 share ) { return share > 0.0f; } );
        if ( in == 3 )
            indices.insert( indices.end(), corners.begin(), corners.end() );
        if ( in == 0 or in == 3 )
            return;
        vector<u32> cut;
        for ( size_t at = 0; at < 3; ++at )
        {
            const size_t next = ( at + 1 ) % 3;
            if ( shares[at] > 0.0f )
                cut.push_back( corners[at] );
            if ( ( shares[at] > 0.0f ) == ( shares[next] > 0.0f ) )
                continue;
            const ModelVertex a = mesh.mVertices[corners[at]];
            const ModelVertex b = mesh.mVertices[corners[next]];
            const f32 along = shares[at] / ( shares[at] - shares[next] );
            cut.push_back( static_cast<u32>( mesh.mVertices.size() ) );
            mesh.mVertices.push_back( ModelVertex{ .mPosition = glm::mix( a.mPosition, b.mPosition, along ),
                                                   .mNormal = glm::normalize( glm::mix( a.mNormal, b.mNormal, along ) ),
                                                   .mUv = glm::mix( a.mUv, b.mUv, along ) } );
        }
        for ( size_t at = 1; at + 1 < cut.size(); ++at )
            indices.insert( indices.end(), { cut[0], cut[at], cut[at + 1] } );
    };
    for ( u32 z = 0; z + 1 < terrain.mSide; ++z )
        for ( u32 x = 0; x + 1 < terrain.mSide; ++x )
        {
            const auto vertex = [&]( u32 i, u32 j ) { return static_cast<u32>( terrain.At( x + i, z + j ) ); };
            add( { vertex( 0, 0 ), vertex( 0, 1 ), vertex( 1, 1 ) } );
            add( { vertex( 0, 0 ), vertex( 1, 1 ), vertex( 1, 0 ) } );
        }
    if ( layer != 0 )
    {
        // The points of its own alone: its box is where it is.
        vector<ModelVertex> kept;
        vector<u32> places( mesh.mVertices.size(), numeric_limits<u32>::max() );
        for ( u32& index : indices )
        {
            if ( places[index] == numeric_limits<u32>::max() )
            {
                places[index] = static_cast<u32>( kept.size() );
                kept.push_back( mesh.mVertices[index] );
            }
            index = places[index];
        }
        mesh.mVertices = std::move( kept );
    }
    if ( not mesh.mVertices.empty() )
        Bound( model );
    return model;
}

TerrainModels::TerrainModels( AssetRegistry& assets, const AssetId& terrainId )
    : mAssets( assets ),
      mAsset( assets.Load<TerrainAsset>( terrainId ) )
{
}

void TerrainModels::Refresh()
{
    const auto terrainMaybe = mAsset.TryGet();
    if ( not terrainMaybe )
        return;
    const auto now = chrono::steady_clock::now();
    if ( mSeenMaybe == mAsset.Entry().Version() )
    {
        if ( not mResting and now - mChangedAt >= cRest )
        {
            mResting = true;
            ++mSettled;
        }
        return;
    }
    BUBBLE_PROFILE_ZONE_NAMED( "Terrain: refresh" );
    const TerrainAsset& terrain = *terrainMaybe;
    const bool first = not mSeenMaybe;
    mSeenMaybe = mAsset.Entry().Version();
    const u32 along = PiecesAlong( terrain );
    const bool anew = first or terrain.mSide != mMade.mSide or terrain.mStep != mMade.mStep;
    if ( anew )
    {
        mPieces.clear();
        while ( mPieceIds.size() < size_t{ along } * along )
            mPieceIds.push_back( AssetId::Generate() );
        mPieces.resize( size_t{ along } * along );
    }
    bool changed = anew;
    for ( u32 row = 0; row < along; ++row )
        for ( u32 column = 0; column < along; ++column )
        {
            if ( not anew and SamePiece( terrain, mMade, column, row ) )
                continue;
            changed = true;
            const size_t at = size_t{ row } * along + column;
            mPieces[at] = mAssets.Set( mPieceIds[at], TerrainPiece( terrain, column, row ) );
        }
    if ( anew or terrain.mShares != mMade.mShares )
    {
        changed = true;
        mSharesMap = mAssets.Set( mSharesMapId, MapOfShares( terrain ) );
    }
    if ( not changed )
        return;
    mMade = terrain;
    if ( first )
    {
        ++mSettled;
        return;
    }
    mResting = false;
    mChangedAt = now;
}

AssetRef<ModelAsset> TerrainModels::Ground( u32 layer )
{
    if ( layer > cTerrainLayers or mSettled == 0 )
        return {};
    GroundModel& ground = mGrounds[layer];
    if ( ground.mSettled != mSettled )
    {
        ground.mSettled = mSettled;
        ground.mModel = mAssets.Set( ground.mId, TerrainGround( mMade, layer ) );
    }
    return ground.mModel;
}

OptRef<const TerrainAsset> TryTerrain( const Scene& scene, Entity entity )
{
    const auto runtimeMaybe = scene.TryGet<TerrainRuntime>( entity );
    if ( not runtimeMaybe or runtimeMaybe->mModels->Settled() == 0 )
        return nullopt;
    return runtimeMaybe->mModels->Asset().TryGet();
}

u32 LayerOf( i32 field )
{
    return static_cast<u32>( clamp( field, 0, static_cast<i32>( cTerrainLayers ) ) );
}

vector<Entity> TerrainWatch::Changed( const Scene& scene )
{
    vector<Entity> changed;
    for ( const Entity entity : scene.EntitiesWith<TerrainRuntime>() )
    {
        const Ref<TerrainModels>& models = scene.Get<TerrainRuntime>( entity ).mModels;
        pair<Ref<TerrainModels>, u32>& seen = mSeen[entity];
        if ( const pair<Ref<TerrainModels>, u32> now{ models, models->Settled() }; seen != now )
        {
            seen = now;
            changed.push_back( entity );
        }
    }
    if ( mSeen.size() > scene.EntitiesWith<TerrainRuntime>().size() )
        erase_if( mSeen, [&]( const auto& at ) {
            const bool gone = not scene.Alive( at.first ) or not scene.Has<TerrainRuntime>( at.first );
            if ( gone )
                changed.push_back( at.first );
            return gone;
        } );
    ranges::sort( changed, {}, []( Entity entity ) { return static_cast<u32>( entity ); } );
    return changed;
}

namespace
{
// What all the worlds share: a terrain's models while any world has it, and
// the layers' shader.
struct SharedTerrains
{
    hmap<AssetId, WeakRef<TerrainModels>> mModels;
    AssetRef<ShaderAsset> mShader;
};

class TerrainKeeper final : public Module
{
public:
    TerrainKeeper( World& world, AssetRegistry& assets, Ref<SharedTerrains> shared )
        : mWorld( world ),
          mAssets( assets ),
          mShared( std::move( shared ) )
    {
        const auto touch = [this]( Entity entity ) { Touch( entity ); };
        world.OnAdded<Terrain>( touch );
        for ( const Name field : { "asset"_n, "layers"_n, "tile"_n } )
            world.OnChanged<Terrain>( field, touch );
        world.OnRemoved<Terrain>( [this]( Entity entity ) {
            mHeld.erase( entity );
            mWorld.GetScene().Remove<TerrainRuntime>( entity );
        } );
        // Before a step's physics, and each frame for a world that has none.
        world.AddStep( Phase::Physics, [this]( f32 ) { Refresh(); } );
        world.AddStep( Phase::Animation, [this]( f32 ) { Refresh(); } );
    }

private:
    // A layer's material and its bases, the last one's last.
    struct Layer
    {
        vector<AssetRef<MaterialAsset>> mChain;
    };

    struct Held
    {
        bool mTouched = true;
        array<Layer, cTerrainLayers> mLayers;
        // The layers' versions the material was made from.
        vector<u32> mSeen;
        AssetId mMaterialId = AssetId::Generate();
        AssetId mToldOf;
    };

    void Touch( Entity entity )
    {
        Scene& scene = mWorld.GetScene();
        Held& held = mHeld[entity];
        held.mTouched = true;
        const AssetId terrainId = scene.Get<Terrain>( entity ).mAsset;
        if ( not terrainId )
        {
            scene.Remove<TerrainRuntime>( entity );
            return;
        }
        WeakRef<TerrainModels>& known = mShared->mModels[terrainId];
        Ref<TerrainModels> models = known.lock();
        if ( not models )
            known = models = CreateRef<TerrainModels>( mAssets, terrainId );
        TerrainRuntime runtime{ .mModels = std::move( models ), .mMaterial = {} };
        if ( const auto beforeMaybe = scene.TryGet<TerrainRuntime>( entity ) )
            runtime.mMaterial = beforeMaybe->mMaterial;
        scene.Add<TerrainRuntime>( entity, std::move( runtime ) );
        Refresh();
    }

    void Refresh()
    {
        Scene& scene = mWorld.GetScene();
        for ( auto& [entity, held] : mHeld )
        {
            const auto runtimeMaybe = scene.TryGet<TerrainRuntime>( entity );
            if ( not runtimeMaybe )
                continue;
            TerrainModels& models = *runtimeMaybe->mModels;
            models.Refresh();
            if ( models.Asset().State() == AssetState::Failed and
                 std::exchange( held.mToldOf, models.Asset().Entry().Id() ) != models.Asset().Entry().Id() )
                LogError( "{}: terrain.asset: {}", Describe( scene, entity ), models.Asset().Entry().Error() );
            if ( models.SharesMap() )
                Dress( entity, held, *runtimeMaybe );
        }
    }

    // The layers' materials as the one the terrain is drawn with.
    void Dress( Entity entity, Held& held, TerrainRuntime& runtime )
    {
        const Terrain& terrain = mWorld.GetScene().Get<Terrain>( entity );
        // The versions of what the layers have now; nothing while one loads.
        const auto versions = [&]() -> opt<vector<u32>> {
            vector<u32> seen;
            for ( const Layer& layer : held.mLayers )
                for ( const AssetRef<MaterialAsset>& materialRef : layer.mChain )
                {
                    if ( materialRef.State() == AssetState::Loading )
                        return nullopt;
                    seen.push_back( materialRef.Entry().Version() );
                }
            return seen;
        };
        if ( not held.mTouched )
            if ( const auto seenMaybe = versions(); not seenMaybe or *seenMaybe == held.mSeen )
                return;
        for ( u32 layer = 0; layer < cTerrainLayers; ++layer )
        {
            vector<AssetRef<MaterialAsset>> chain;
            AssetId next = layer < terrain.mLayers.size() ? terrain.mLayers[layer] : AssetId();
            // Bases that go round are the renderer's to tell of; here they
            // end.
            while ( next and chain.size() < 16 )
            {
                chain.push_back( mAssets.Load<MaterialAsset>( next ) );
                const auto materialMaybe = chain.back().TryGet();
                next = materialMaybe ? materialMaybe->mBase : AssetId();
            }
            // The old ones let go once the new are held, or they would load
            // again each time.
            held.mLayers[layer].mChain = std::move( chain );
        }
        auto seenMaybe = versions();
        if ( not seenMaybe )
            return;
        const bool told = not held.mTouched;
        held.mTouched = false;
        held.mSeen = std::move( *seenMaybe );

        if ( not mShared->mShader )
            mShared->mShader =
                mAssets.Set( AssetId::Generate(), ShaderAsset{ .mSource = string( EngineShader( "terrain.wgsl" ) ) } );
        MaterialAsset made;
        made.mShader = mShared->mShader.Entry().Id();
        MaterialValue roughness{ .mNumbers = { 0.95f, 0.95f, 0.95f, 0.9f }, .mTexture = {} };
        MaterialValue normalScale{ .mNumbers = vector<f32>( cTerrainLayers, 1.0f ), .mTexture = {} };
        for ( u32 layer = 0; layer < cTerrainLayers; ++layer )
        {
            const vector<AssetRef<MaterialAsset>>& chain = held.mLayers[layer].mChain;
            if ( chain.empty() )
                continue;
            for ( const AssetRef<MaterialAsset>& materialRef : chain )
                if ( materialRef.State() == AssetState::Failed )
                    LogError( "{}: terrain.layers: {}", Describe( mWorld.GetScene(), entity ),
                              materialRef.Entry().Error() );
            if ( const auto rootMaybe = chain.back().TryGet(); rootMaybe and rootMaybe->mShader and not told )
                LogWarning( "{}: terrain.layers: {} has a shader of its own, which a layer is not drawn with: only "
                            "base_color, base_color_map, normal_map, normal_scale and roughness count",
                            Describe( mWorld.GetScene(), entity ), chain.front().Entry().Path().View() );
            // The first of the chain that sets it.
            const auto valueOf = [&]( string_view name ) -> OptRef<const MaterialValue> {
                for ( const AssetRef<MaterialAsset>& materialRef : chain )
                    if ( const auto materialMaybe = materialRef.TryGet() )
                        for ( const auto& [param, value] : materialMaybe->mParams )
                            if ( param == name )
                                return value;
                return nullopt;
            };
            const auto colorMaybe = valueOf( "base_color" );
            made.mParams.emplace_back( format( "color_{}", layer + 1 ),
                                       colorMaybe and colorMaybe->mNumbers.size() == 4
                                           ? *colorMaybe
                                           : MaterialValue{ .mNumbers = { 1, 1, 1, 1 }, .mTexture = {} } );
            if ( const auto mapMaybe = valueOf( "base_color_map" ); mapMaybe and mapMaybe->mTexture )
                made.mParams.emplace_back( format( "color_map_{}", layer + 1 ), *mapMaybe );
            if ( const auto mapMaybe = valueOf( "normal_map" ); mapMaybe and mapMaybe->mTexture )
                made.mParams.emplace_back( format( "normal_map_{}", layer + 1 ), *mapMaybe );
            const auto number = [&]( string_view name, f32 otherwise ) {
                const auto numberMaybe = valueOf( name );
                return numberMaybe and numberMaybe->mNumbers.size() == 1 ? numberMaybe->mNumbers.front() : otherwise;
            };
            roughness.mNumbers[layer] = number( "roughness", 0.5f );
            normalScale.mNumbers[layer] = number( "normal_scale", 1.0f );
        }
        made.mParams.emplace_back( "roughness", std::move( roughness ) );
        made.mParams.emplace_back( "normal_scale", std::move( normalScale ) );
        made.mParams.emplace_back( "tile",
                                   MaterialValue{ .mNumbers = { max( terrain.mTile, 0.01f ) }, .mTexture = {} } );
        made.mParams.emplace_back(
            "shares_map", MaterialValue{ .mNumbers = {}, .mTexture = runtime.mModels->SharesMap().Entry().Id() } );
        runtime.mMaterial = mAssets.Set( held.mMaterialId, std::move( made ) );
    }

    World& mWorld;
    AssetRegistry& mAssets;
    Ref<SharedTerrains> mShared;
    hmap<Entity, Held> mHeld;
};
}

void DescribeTerrain( Reflection& reflection, ComponentTypes& componentTypes )
{
    reflection.Type<Terrain>( "terrain" )
        .Note( "Ground made of heights, shaped in the editor with brushes: hills, a valley, banks. It is walked on "
               "and collided with as it is - no collider -, and a navmesh, grass and scatters lie on it" )
        .Field<&Terrain::mAsset>( "asset", { .mTooltip = "The .terrain with its heights and what covers it",
                                             .mAssetKind = cTerrainKind.data() } )
        .Field<&Terrain::mLayers>(
            "layers", { .mTooltip = "Up to four materials it is painted with, the first under all the rest: their "
                                    "color, color map, normal map and roughness",
                        .mAssetKind = cMaterialKind.data() } )
        .Field<&Terrain::mTile>(
            "tile", { .mMin = 0.1f, .mMax = 1000, .mTooltip = "Meters a layer's image goes across before it repeats" } )
        .Field<&Terrain::mCastsShadows>( "casts_shadows", { .mTooltip = "Its hills shade the ground behind them" } );
    componentTypes.Add<Terrain>( "rendering" );
}

ModuleType TerrainModule( AssetRegistry& assets )
{
    return ModuleType{
        .mName = "terrain",
        .mDescribe = []( Reflection&, ComponentTypes& ) {},
        .mCreate = [&assets, shared = CreateRef<SharedTerrains>()]( World& world ) -> Scope<Module> {
            return CreateScope<TerrainKeeper>( world, assets, shared );
        },
        .mInEditor = true,
    };
}
}
