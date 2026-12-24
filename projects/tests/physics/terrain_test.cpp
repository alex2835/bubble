// A terrain stood on: rays and boxes meet it where it is drawn, it changes
// under them, and a navmesh lies on it.
#include "bubble/assets/terrain_asset.hpp"
#include "bubble/navigation/navigation.hpp"
#include "bubble/render/terrain.hpp"
#include "bubble/types/algorithm.hpp"
#include "physics/physics_fixture.hpp"

using namespace bubble;
using namespace bubble::test;

namespace
{
struct TerrainFixture : PhysicsFixture
{
    TerrainFixture()
        : PhysicsFixture( []( App& app, AssetRegistry& assets ) {
              RegisterMaterialLoader( assets );
              RegisterTerrainLoader( assets );
              app.AddModule( TerrainModule( assets ) );
              app.AddModule( NavigationModule( assets ) );
          } )
    {
    }

    Entity Ground( Scene& scene, const TerrainAsset& terrain, Transform transform = {} )
    {
        const Entity ground = Place( scene, "ground", transform );
        scene.Add<Terrain>( ground,
                            Terrain{ .mAsset = Add( "ground.terrain", WriteTerrainAsset( terrain ), cTerrainKind ) } );
        return ground;
    }
};

TerrainAsset Bumps( u32 side, f32 step )
{
    TerrainAsset terrain = MakeTerrain( side, step );
    for ( size_t at = 0; at < terrain.mHeights.size(); ++at )
        terrain.mHeights[at] = static_cast<f32>( ( at * 7919 ) % 101 ) * 0.02f;
    return terrain;
}
}

TEST_CASE( "A ray meets a terrain where it is drawn, whichever half of a square it falls in" )
{
    TerrainFixture f;
    Scene scene;
    const TerrainAsset terrain = Bumps( 34, 0.5f );
    // Turned, moved and larger, as any entity may be.
    const Transform transform{ .mPosition = { 3.0f, 1.0f, -2.0f },
                               .mRotation = { 0.0f, 0.5f, 0.0f },
                               .mScale = { 2.0f, 1.5f, 2.0f } };
    const Entity ground = f.Ground( scene, terrain, transform );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 2 );
    const mat4 matrix = LocalMatrix( transform );
    i32 met = 0;
    for ( i32 z = -7; z <= 7; ++z )
        for ( i32 x = -7; x <= 7; ++x )
        {
            const vec2 place( static_cast<f32>( x ) * 1.07f + 0.13f, static_cast<f32>( z ) * 1.03f + 0.31f );
            const vec3 at( matrix * vec4( place.x, *terrain.TryHeightAt( place ), place.y, 1.0f ) );
            const auto hitMaybe =
                world.Get<PhysicsWorld>().TryRaycast( at + vec3( 0.0f, 9.0f, 0.0f ), at - vec3( 0.0f, 9.0f, 0.0f ) );
            REQUIRE( hitMaybe );
            CHECK( hitMaybe->mEntity == ground );
            CHECK( hitMaybe->mPoint.y == doctest::Approx( at.y ).epsilon( 0.01 ) );
            ++met;
        }
    CHECK( met == 225 );
}

TEST_CASE( "A crate rests on a terrain, and on the terrain raised under it" )
{
    TerrainFixture f;
    Scene scene;
    TerrainAsset terrain = MakeTerrain( 33, 1.0f );
    const Entity ground = f.Ground( scene, terrain );
    const Entity crate = PhysicsFixture::Crate( scene, "crate", vec3( 0.3f, 2.0f, 0.4f ) );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 120 );
    CHECK( PhysicsFixture::PositionOf( world, crate ).y == doctest::Approx( 0.5f ).epsilon( 0.03 ) );

    for ( f32& height : terrain.mHeights )
        height = -3.0f;
    f.mAssets.Set( world.GetScene().Get<Terrain>( ground ).mAsset, terrain );
    f.Steps( world, 1 );
    this_thread::sleep_for( chrono::milliseconds( 200 ) );
    f.Steps( world, 1 );
    world.Get<PhysicsWorld>().TrySetVelocity( crate, vec3( 0.0f, -0.1f, 0.0f ) );
    f.Steps( world, 180 );
    CHECK( PhysicsFixture::PositionOf( world, crate ).y == doctest::Approx( -2.5f ).epsilon( 0.03 ) );

    world.GetScene().Remove<Terrain>( ground );
    f.Steps( world, 1 );
    CHECK_FALSE( world.Get<PhysicsWorld>().TryRaycast( vec3( 9.0f, 5.0f, 9.0f ), vec3( 9.0f, -9.0f, 9.0f ) ) );
}

TEST_CASE( "A terrain never moves: a rigid_body on it is told so" )
{
    TerrainFixture f;
    Scene scene;
    const Entity ground = f.Ground( scene, MakeTerrain( 9, 1.0f ) );
    scene.Add<RigidBody>( ground );
    LogWatch log;
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 30 );
    CHECK( log.Saw( LogLevel::Error, { "/ground: a terrain never moves: its rigid_body is not heard" } ) );
    CHECK( PhysicsFixture::PositionOf( world, ground ).y == 0.0f );
}

TEST_CASE( "A navmesh lies on a terrain, and a path goes round what is too steep of it" )
{
    TerrainFixture f;
    Scene scene;
    TerrainAsset terrain = MakeTerrain( 33, 1.0f );
    // A wall of ground across the middle, open toward +Z.
    for ( u32 row = 0; row < 24; ++row )
        terrain.mHeights[terrain.At( 16, row )] = 6.0f;
    f.Ground( scene, terrain );
    const Entity navmesh = PhysicsFixture::Place( scene, "navmesh", Transform{} );
    scene.Add<Navmesh>( navmesh, Navmesh{ .mSize = { 32.0f, 16.0f, 32.0f }, .mIgnores = {} } );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 5 );
    const auto pathMaybe =
        world.Get<NavigationWorld>().TryFindPath( vec3( -6.0f, 0.0f, 0.0f ), vec3( 6.0f, 0.0f, 0.0f ) );
    REQUIRE( pathMaybe );
    f32 farthest = -16.0f;
    for ( const vec3 corner : pathMaybe->mPoints )
        farthest = max( farthest, corner.z );
    CHECK( farthest > 7.0f );
}
