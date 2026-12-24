// Terrains: the file, the ground asked for its height and hit by a ray, the
// pieces it is drawn in, the ground of one layer; kept in step with the asset
// in a world, under grass and scatters, and drawn in its layers' colors. The
// drawing is not on the web, as gpu_test.cpp.
#include "bubble/assets/terrain_asset.hpp"
#include "bubble/data/binary.hpp"
#include "bubble/render/scatter.hpp"
#include "bubble/render/terrain.hpp"
#include "bubble/types/algorithm.hpp"
#ifndef __EMSCRIPTEN__
#include "render/render_fixture.hpp"
#endif
#include <doctest.h>

using namespace bubble;

namespace
{
// Waves of a few meters, unlike along X and Z.
TerrainAsset Waves( u32 side, f32 step )
{
    TerrainAsset terrain = MakeTerrain( side, step );
    for ( u32 row = 0; row < side; ++row )
        for ( u32 column = 0; column < side; ++column )
            terrain.mHeights[terrain.At( column, row )] =
                sin( static_cast<f32>( column ) * 0.31f ) * 2.0f + cos( static_cast<f32>( row ) * 0.17f ) * 1.5f;
    return terrain;
}

// The triangles of a level that are not its hem: those wound upward.
size_t UpwardOf( const ModelMesh& mesh, const ModelLod& lod )
{
    size_t upward = 0;
    for ( size_t at = 0; at < lod.mIndices.size(); at += 3 )
    {
        const vec3 a = mesh.mVertices[lod.mIndices[at]].mPosition;
        const vec3 b = mesh.mVertices[lod.mIndices[at + 1]].mPosition;
        const vec3 c = mesh.mVertices[lod.mIndices[at + 2]].mPosition;
        upward += glm::cross( b - a, c - a ).y > 1e-4f ? 1 : 0;
    }
    return upward;
}
}

TEST_CASE( "A terrain's file comes back as it was written, and a wrong one says what is wrong" )
{
    TerrainAsset terrain = Waves( 5, 0.5f );
    terrain.mShares[7] = TerrainShares{ 10, 200, 45, 0 };
    const string bytes = WriteTerrainAsset( terrain );
    const auto readMaybe = TryReadTerrainAsset( bytes );
    REQUIRE_MESSAGE( readMaybe, readMaybe.error() );
    CHECK( *readMaybe == terrain );

    CHECK( TryReadTerrainAsset( "png" ).error() == "not a terrain: it does not begin with BTER" );
    CHECK( TryReadTerrainAsset( bytes.substr( 0, 10 ) ).error() == "cut short" );
    CHECK( TryReadTerrainAsset( bytes.substr( 0, bytes.size() - 3 ) ).error() ==
           "197 bytes of heights and layers, not 200" );
    BinaryWriter other;
    other.Bytes( "BTER"sv );
    other.U32( 9 );
    CHECK( TryReadTerrainAsset( other.Take() ).error() == "a terrain of version 9, this engine reads 1" );
    BinaryWriter large;
    large.Bytes( "BTER"sv );
    large.U32( 1 );
    large.U32( 100000 );
    large.F32( 1.0f );
    CHECK( TryReadTerrainAsset( large.Take() ).error() == "100000 points a side: from 2 to 2049" );
}

TEST_CASE( "A terrain says its height at a place, and where a ray first meets it" )
{
    TerrainAsset terrain = MakeTerrain( 3, 2.0f );
    // One corner of the square nearest -X and -Z raised, its cut the other
    // way from it.
    terrain.mHeights[terrain.At( 1, 0 )] = 4.0f;
    CHECK( terrain.Size() == 4.0f );
    CHECK( *terrain.TryHeightAt( vec2( 0.0f, -2.0f ) ) == doctest::Approx( 4.0f ) );
    CHECK( *terrain.TryHeightAt( vec2( -1.0f, -2.0f ) ) == doctest::Approx( 2.0f ) );
    // On the cut and past it there is nothing of it.
    CHECK( *terrain.TryHeightAt( vec2( -1.0f, -1.0f ) ) == doctest::Approx( 0.0f ) );
    CHECK( *terrain.TryHeightAt( vec2( -1.5f, -0.5f ) ) == doctest::Approx( 0.0f ) );
    CHECK( *terrain.TryHeightAt( vec2( -0.5f, -1.5f ) ) == doctest::Approx( 2.0f ) );
    CHECK_FALSE( terrain.TryHeightAt( vec2( 2.1f, 0.0f ) ) );

    const TerrainAsset waves = Waves( 65, 1.0f );
    const vec3 from( 3.0f, 30.0f, 5.0f );
    const vec3 along = glm::normalize( vec3( 0.4f, -1.0f, -0.3f ) );
    const auto hitMaybe = waves.TryHit( from, along, 100.0f );
    REQUIRE( hitMaybe );
    CHECK( hitMaybe->y == doctest::Approx( *waves.TryHeightAt( vec2( hitMaybe->x, hitMaybe->z ) ) ).epsilon( 0.01 ) );
    CHECK( glm::length( glm::cross( glm::normalize( *hitMaybe - from ), along ) ) < 1e-3f );
    CHECK_FALSE( waves.TryHit( from, -along, 100.0f ) );
    CHECK_FALSE( waves.TryHit( from, along, 5.0f ) );
    // From beyond its edge it is met too.
    CHECK( waves.TryHit( vec3( -60.0f, 20.0f, 0.0f ), glm::normalize( vec3( 1.0f, -0.4f, 0.0f ) ), 200.0f ) );
}

TEST_CASE( "A terrain's piece is the ground with fewer points for the distance, no crack showing beside it" )
{
    const TerrainAsset terrain = Waves( 129, 1.0f );
    const ModelAsset piece = TerrainPiece( terrain, 1, 0 );
    REQUIRE( piece.mMeshes.size() == 1 );
    const ModelMesh& mesh = piece.mMeshes.front();
    REQUIRE( mesh.mLods.size() == 5 );
    // Two a square, a quarter as many each level.
    size_t wanted = 64 * 64 * 2;
    for ( const ModelLod& lod : mesh.mLods )
    {
        CHECK( UpwardOf( mesh, lod ) == wanted );
        wanted /= 4;
    }
    CHECK( mesh.mLods[0].mError == 0.0f );
    CHECK( ranges::is_sorted( mesh.mLods, {}, &ModelLod::mError ) );
    CHECK( mesh.mLods[1].mError > 0.0f );
    // Its hem reaches past what the coarsest strays.
    CHECK( piece.mMin.y < ranges::min( terrain.mHeights ) - mesh.mLods.back().mError );
    // It is where it is in the whole.
    CHECK( piece.mMin.x == doctest::Approx( 0.0f ) );
    CHECK( piece.mMax.x == doctest::Approx( 64.0f ) );
    CHECK( piece.mMin.z == doctest::Approx( -64.0f ) );
    CHECK( piece.mMax.z == doctest::Approx( 0.0f ) );
    // The points along the seam and their normals are the neighbour's.
    const ModelAsset beside = TerrainPiece( terrain, 0, 0 );
    for ( u32 row = 0; row <= 64; ++row )
    {
        const ModelVertex& a = beside.mMeshes.front().mVertices[row * 65 + 64];
        const ModelVertex& b = mesh.mVertices[row * 65];
        CHECK( a.mPosition == b.mPosition );
        CHECK( a.mNormal == b.mNormal );
    }
    // A side that does not divide has a smaller last piece.
    const ModelAsset last = TerrainPiece( Waves( 71, 1.0f ), 1, 1 );
    CHECK( UpwardOf( last.mMeshes.front(), last.mMeshes.front().mLods.front() ) == 6 * 6 * 2 );
}

TEST_CASE( "A layer's ground is where it covers half at least, cut between the points" )
{
    TerrainAsset terrain = MakeTerrain( 5, 1.0f );
    // The two columns nearest +X are the second layer's.
    for ( u32 row = 0; row < 5; ++row )
        for ( u32 column = 3; column < 5; ++column )
            terrain.mShares[terrain.At( column, row )] = TerrainShares{ 0, 255, 0, 0 };
    const ModelAsset whole = TerrainGround( terrain, 0 );
    CHECK( whole.mMeshes.front().mLods.front().mIndices.size() == 4 * 4 * 2 * 3 );
    const auto areaOf = []( const ModelAsset& ground ) {
        const ModelMesh& mesh = ground.mMeshes.front();
        f32 area = 0;
        const vector<u32>& indices = mesh.mLods.front().mIndices;
        for ( size_t at = 0; at < indices.size(); at += 3 )
            area += glm::cross( mesh.mVertices[indices[at + 1]].mPosition - mesh.mVertices[indices[at]].mPosition,
                                mesh.mVertices[indices[at + 2]].mPosition - mesh.mVertices[indices[at]].mPosition )
                        .y *
                    0.5f;
        return area;
    };
    CHECK( areaOf( whole ) == doctest::Approx( 16.0f ) );
    // Half a square past the points it covers.
    CHECK( areaOf( TerrainGround( terrain, 2 ) ) == doctest::Approx( 1.5f * 4.0f ) );
    CHECK( areaOf( TerrainGround( terrain, 1 ) ) == doctest::Approx( 2.5f * 4.0f ) );
    CHECK( TerrainGround( terrain, 3 ).mMeshes.front().mLods.front().mIndices.empty() );
}

#ifndef __EMSCRIPTEN__
namespace
{
using namespace bubble::test;

constexpr i32 cSize = 96;

// A flat terrain 32 across under a white sky, its half toward +X the second
// layer's, the eye over its middle looking straight down: X is right.
struct Field : RenderFixture
{
    Scene mScene;
    Entity mGround;
    AssetId mTerrain;

    Field() : RenderFixture( cSize )
    {
        RegisterTerrainLoader( mAssets );
        mApp.AddModule( TerrainModule( mAssets ) );
        mApp.AddModule( ScatterModule( mAssets ) );
        const Color white{ .mR = 1.0f, .mG = 1.0f, .mB = 1.0f, .mA = 1.0f };
        mScene.Add<Sky>( Child( "sky" ), Sky{ .mZenith = white, .mHorizon = white, .mGround = white } );
        const Entity eye = Child( "eye" );
        mScene.Add<Transform>(
            eye, Transform{ .mPosition = { 0.0f, 16.0f, 0.0f }, .mRotation = { -1.5707963f, 0.0f, 0.0f } } );
        mScene.Add<Camera>( eye );
        TerrainAsset terrain = MakeTerrain( 33, 1.0f );
        for ( u32 row = 0; row < 33; ++row )
            for ( u32 column = 17; column < 33; ++column )
                terrain.mShares[terrain.At( column, row )] = TerrainShares{ 0, 255, 0, 0 };
        mTerrain = Import( "terrains/field.terrain", WriteTerrainAsset( terrain ), cTerrainKind );
        mGround = Child( "ground" );
        mScene.Add<Transform>( mGround );
    }

    Entity Child( string_view name, Entity parent = Entity::Null )
    {
        return CreateChild( mScene, parent == Entity::Null ? mScene.Root() : parent, Make( name ) );
    }

    AssetId Rough( string_view name, string_view color, string_view more = "" )
    {
        return ImportMaterial( format( "materials/{}.mat", name ),
                               format( R"({{ {} "params": {{ "base_color": {}, "roughness": 1 }} }})", more, color ) );
    }
};

vec3 LeftOf( const vector<u8>& pixels )
{
    return ColorAt( pixels, cSize, cSize / 4, cSize / 2 );
}
vec3 RightOf( const vector<u8>& pixels )
{
    return ColorAt( pixels, cSize, cSize * 3 / 4, cSize / 2 );
}
}

TEST_CASE( "A terrain is drawn in its layers' colors, follows them and its asset, and says what a layer cannot do" )
{
    Field f;
    // The second takes its color from its base.
    const AssetId green = f.Rough( "green", "[ 0.05, 0.6, 0.05, 1 ]" );
    f.Rough( "red", "[ 0.7, 0.03, 0.03, 1 ]" );
    const AssetId worn = f.ImportMaterial(
        "materials/worn.mat", format( R"({{ "base": {{ "asset": "{}" }}, "params": {{ "roughness": 0.9 }} }})",
                                      f.mCatalog.TryIdOf( *AssetPath::TryFrom( "materials/red.mat" ) )->ToString() ) );
    f.mScene.Add<Terrain>( f.mGround, Terrain{ .mAsset = f.mTerrain, .mLayers = { green, worn } } );
    World world( f.mApp, std::move( f.mScene ) );
    const vector<u8> pixels = f.Draw( world, 12 );
    CHECK( LeftOf( pixels ).g > LeftOf( pixels ).r * 2.0f );
    CHECK( RightOf( pixels ).r > RightOf( pixels ).g * 2.0f );

    // A base changed is a layer changed.
    f.Rough( "red", "[ 0.03, 0.03, 0.8, 1 ]" );
    REQUIRE( f.mAssets.TryReload( *AssetPath::TryFrom( "materials/red.mat" ) ) );
    CHECK( RightOf( f.Draw( world, 12 ) ).b > RightOf( pixels ).b * 2.0f );

    // Shaped, it is seen so at once: a wall of it before the eye's right.
    TerrainAsset shaped = *f.mAssets.LoadNow<TerrainAsset>( f.mTerrain ).TryGet();
    for ( TerrainShares& shares : shaped.mShares )
        shares = TerrainShares{ 255, 0, 0, 0 };
    f.mAssets.Set( f.mTerrain, shaped );
    CHECK( RightOf( f.Draw( world ) ).g > RightOf( pixels ).g * 2.0f );

    // Taken away, nothing of it is left.
    world.GetScene().Remove<Terrain>( f.mGround );
    f.Draw( world );
    CHECK_FALSE( world.GetScene().Has<TerrainRuntime>( f.mGround ) );
    CHECK( world.Get<RenderScene>().mItems.empty() );
}

TEST_CASE( "Two worlds of one terrain share its models; one piece changed is one piece made again" )
{
    Field f;
    TerrainAsset large = MakeTerrain( 129, 1.0f );
    const AssetId terrainId = f.Import( "terrains/large.terrain", WriteTerrainAsset( large ), cTerrainKind );
    Scene other;
    const Entity ground = CreateChild( other, other.Root(), Make( "ground" ) );
    other.Add<Transform>( ground );
    other.Add<Terrain>( ground, Terrain{ .mAsset = terrainId } );
    f.mScene.Add<Terrain>( f.mGround, Terrain{ .mAsset = terrainId } );
    World world( f.mApp, std::move( f.mScene ) );
    World second( f.mApp, std::move( other ) );
    f.Draw( world );
    second.Frame( 1.0 / 60.0 );
    const Ref<TerrainModels> models = world.GetScene().Get<TerrainRuntime>( f.mGround ).mModels;
    CHECK( second.GetScene().Get<TerrainRuntime>( ground ).mModels == models );
    REQUIRE( models->Pieces().size() == 4 );
    CHECK( models->Settled() == 1 );

    vector<u32> versions;
    for ( const AssetRef<ModelAsset>& piece : models->Pieces() )
        versions.push_back( piece.Entry().Version() );
    large.mHeights[large.At( 100, 20 )] = 5.0f;
    f.mAssets.Set( terrainId, large );
    world.Frame( 1.0 / 60.0 );
    for ( size_t piece = 0; piece < 4; ++piece )
        CHECK( models->Pieces()[piece].Entry().Version() == versions[piece] + ( piece == 1 ? 1 : 0 ) );
    // What stands on it waits till it rests.
    CHECK( models->Settled() == 1 );
    this_thread::sleep_for( chrono::milliseconds( 200 ) );
    world.Frame( 1.0 / 60.0 );
    CHECK( models->Settled() == 2 );
}

TEST_CASE( "Scatters and grass keep to a terrain's layer, and move when it is painted anew" )
{
    Field f;
    f.mScene.Add<Terrain>( f.mGround, Terrain{ .mAsset = f.mTerrain } );
    f.mScene.Add<Grass>( f.mGround, Grass{ .mLayer = 2 } );
    const Entity stones = f.Child( "stones", f.mGround );
    f.mScene.Add<Transform>( stones );
    f.mScene.Add<Scatter>( stones, Scatter{ .mModels = { f.ImportModel( "models/stone.glb", MakeBox( vec3( 0.5f ) ) ) },
                                            .mDensity = 30.0f,
                                            .mLayer = 2 } );
    World world( f.mApp, std::move( f.mScene ) );
    f.Draw( world );
    const auto feet = [&] {
        vector<vec3> places;
        for ( const ScatterPlace& place : world.GetScene().Get<ScatterRuntime>( stones ).mLayout->mPlaces )
            places.push_back( vec3( place.mWorld[3] ) );
        return places;
    };
    REQUIRE( feet().size() > 50 );
    CHECK( ranges::all_of( feet(), []( vec3 foot ) { return foot.x >= 0.49f; } ) );
    const RenderScene& scene = world.Get<RenderScene>();
    REQUIRE( scene.mGrass.size() == 1 );
    CHECK( scene.mGrass.front().mModel.TryGet()->mMin.x == doctest::Approx( 0.5f ) );
    CHECK( f.mView.Stats().mGrassBlades > 0 );

    // The other half its instead, and higher.
    TerrainAsset painted = *f.mAssets.LoadNow<TerrainAsset>( f.mTerrain ).TryGet();
    for ( TerrainShares& shares : painted.mShares )
        shares = TerrainShares{ shares[1], shares[0], 0, 0 };
    for ( f32& height : painted.mHeights )
        height = 2.0f;
    f.mAssets.Set( f.mTerrain, painted );
    f.Draw( world, 2 );
    this_thread::sleep_for( chrono::milliseconds( 200 ) );
    f.Draw( world, 2 );
    REQUIRE( feet().size() > 50 );
    CHECK(
        ranges::all_of( feet(), []( vec3 foot ) { return foot.x <= 0.51f and foot.y == doctest::Approx( 2.0f ); } ) );
    CHECK( world.Get<RenderScene>().mGrass.front().mModel.TryGet()->mMax.x == doctest::Approx( 0.5f ) );
}
#endif
