// Bodies in water, and where a script finds it.
#include "bubble/render/water.hpp"
#include "physics/physics_fixture.hpp"

using namespace bubble;
using namespace bubble::test;

namespace
{
// Ten meters square, its surface at 2; the bottom at -3.
struct Lake : PhysicsFixture
{
    Scene mScene;
    Entity mWater;

    Lake()
    {
        mWater = Child( "water", { 0.0f, 2.0f, 0.0f } );
        mScene.Add<Water>( mWater, Water{ .mWidth = 10.0f, .mLength = 10.0f } );
        const Entity bottom = Child( "bottom", { 0.0f, -3.5f, 0.0f } );
        mScene.Get<Transform>( bottom ).mScale = { 40.0f, 1.0f, 40.0f };
        mScene.Add<BoxCollider>( bottom );
    }

    Entity Child( string_view name, vec3 position )
    {
        return Place( mScene, name, Transform{ .mPosition = position } );
    }

    Entity Floater( string_view name, vec3 position, f32 buoyancy )
    {
        const Entity entity = Child( name, position );
        mScene.Add<BoxCollider>( entity );
        mScene.Add<RigidBody>( entity, RigidBody{ .mMass = 20.0f, .mBuoyancy = buoyancy } );
        return entity;
    }
};
}

TEST_CASE( "What is lighter than water floats, the lighter the higher; what is heavier lies on the bottom" )
{
    Lake f;
    const Entity cork = f.Floater( "cork", { -3.0f, 4.0f, 0.0f }, 4.0f );
    const Entity wood = f.Floater( "wood", { 0.0f, 4.0f, 0.0f }, 1.6f );
    const Entity stone = f.Floater( "stone", { 3.0f, 4.0f, 0.0f }, 0.0f );
    const Entity ashore = f.Floater( "ashore", { 9.0f, 4.0f, 0.0f }, 4.0f );
    World world( f.mApp, std::move( f.mScene ) );
    f.Steps( world, 900 );
    const auto height = [&]( Entity entity ) { return world.GetScene().Get<Transform>( entity ).mPosition.y; };
    // Of a meter's cube, 1 / buoyancy of it is under.
    CHECK( height( cork ) == doctest::Approx( 2.25f ).epsilon( 0.05 ) );
    CHECK( height( wood ) == doctest::Approx( 1.875f ).epsilon( 0.05 ) );
    CHECK( height( stone ) == doctest::Approx( -2.5f ).epsilon( 0.05 ) );
    CHECK( height( ashore ) == doctest::Approx( -2.5f ).epsilon( 0.05 ) );

    // It rises, and they with it.
    world.GetScene().Get<Transform>( f.mWater ).mPosition.y = 3.0f;
    f.Steps( world, 600 );
    CHECK( height( cork ) == doctest::Approx( 3.25f ).epsilon( 0.05 ) );
    CHECK( height( stone ) == doctest::Approx( -2.5f ).epsilon( 0.05 ) );
}

TEST_CASE( "The surface found is the nearest over a point, else the nearest under it, within the water's edges" )
{
    Lake f;
    const Entity pond = f.Child( "pond", { 0.0f, 10.0f, 0.0f } );
    f.mScene.Add<Water>( pond, Water{ .mWidth = 4.0f, .mLength = 4.0f } );
    const vector<WaterPlace> waters = WatersOf( f.mScene );
    const auto at = [&]( vec3 point ) {
        const auto surfaceMaybe = TrySurfaceAt( waters, point );
        return surfaceMaybe ? surfaceMaybe->mHeight : -100.0f;
    };
    CHECK( at( { 0.0f, 0.0f, 0.0f } ) == doctest::Approx( 2.0f ) );
    CHECK( at( { 0.0f, 5.0f, 0.0f } ) == doctest::Approx( 10.0f ) );
    CHECK( at( { 0.0f, 12.0f, 0.0f } ) == doctest::Approx( 10.0f ) );
    CHECK( at( { 4.0f, 5.0f, 0.0f } ) == doctest::Approx( 2.0f ) );
    CHECK( at( { 6.0f, 0.0f, 0.0f } ) == -100.0f );
}

TEST_CASE( "A script asks where the water is and sends rings over it" )
{
    Lake f;
    const Entity asks = f.Child( "asks", { 1.0f, 0.0f, 1.0f } );
    f.mScene.Add<Script>( asks, Script{ .mAsset = f.AddScript( "scripts/asks.luau", R"(
type Self = { entity: entity }
function on_start( self: Self )
    local at = self.entity.transform.position
    local over = water.surface( at )
    record( if over then string.format( "%.1f", over ) else "dry" )
    record( tostring( water.surface( at + vector.create( 50, 0, 0 ) ) ) )
    water.ring( at )
    water.ring( at, 1 )
end
)" ) } );
    World world( f.mApp, std::move( f.mScene ) );
    f.Steps( world, 2 );
    world.Frame( 0.01f );
    CHECK( f.mRecorded == vector<string>{ "2.0", "nil" } );
    CHECK( world.Get<RenderScene>().mWaterRings.size() == 2 );
}
