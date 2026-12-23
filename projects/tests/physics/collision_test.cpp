// The collision component: layers and what passes through them, triggers
// told of who is in them, a still body's friction; and what physics moves,
// smooth in the frames between its steps.
#include "bubble/types/algorithm.hpp"
#include "log_watch.hpp"
#include "physics/physics_fixture.hpp"

using namespace bubble;
using namespace bubble::test;

namespace
{
// Says who came in and who left, and whether they are still there.
constexpr string_view cTold = R"(
function on_trigger_enter( self, other )
    record( self.entity.name .. " +" .. other.name )
end
function on_trigger_exit( self, other )
    record( self.entity.name .. " -" .. ( if other.alive then other.name else "gone" ) )
end
)";

Entity Zone( Scene& scene, string_view name, Transform transform, Entity parent = Entity::Null )
{
    const Entity zone = PhysicsFixture::Place( scene, name, transform, parent );
    scene.Add<BoxCollider>( zone, BoxCollider{ .mSize = vec3( 2.0f ) } );
    Collision collision;
    collision.mTrigger = true;
    scene.Add<Collision>( zone, collision );
    return zone;
}

void Told( Scene& scene, Entity entity, const AssetId& script )
{
    scene.Add<Script>( entity, Script{ .mAsset = script, .mProps = Value( Value::Record{} ) } );
}

Entity Hero( Scene& scene, vec3 position )
{
    const Entity hero = PhysicsFixture::Place( scene, "hero", Transform{ .mPosition = position } );
    scene.Add<CharacterController>( hero );
    return hero;
}

Collision On( Name layer, vector<Name> ignores = {} )
{
    Collision collision;
    collision.mLayer = layer;
    collision.mIgnores = std::move( ignores );
    return collision;
}
}

TEST_CASE( "A trigger tells its script and theirs of a character and a body coming in and leaving, and stops neither" )
{
    PhysicsFixture f;
    const AssetId script = f.AddScript( "scripts/told.luau", cTold );
    Scene scene;
    const Entity zone = Zone( scene, "zone", Transform{} );
    Told( scene, zone, script );
    const Entity hero = Hero( scene, vec3( -4.0f, 0.0f, 0.0f ) );
    Told( scene, hero, script );
    PhysicsFixture::Crate( scene, "crate", vec3( 0.0f, 5.0f, 0.0f ) );
    World world( f.mApp, std::move( scene ) );
    world.Get<PhysicsWorld>().TrySetCharacterVelocity( hero, vec3( 6.0f, 0.0f, 0.0f ) );
    f.Steps( world, 20 );
    CHECK( f.TakeRecorded().empty() );
    f.Steps( world, 120 );
    vector<string> told = f.TakeRecorded();
    ranges::sort( told );
    CHECK( told ==
           vector<string>{ "hero +zone", "hero -zone", "zone +crate", "zone +hero", "zone -crate", "zone -hero" } );
    CHECK( PhysicsFixture::PositionOf( world, hero ).x > 5.0f );
}

TEST_CASE( "One gone inside a trigger has left it; a trigger gone lets everyone out" )
{
    PhysicsFixture f;
    const AssetId script = f.AddScript( "scripts/told.luau", cTold );
    Scene scene;
    const Entity zone = Zone( scene, "zone", Transform{} );
    Told( scene, zone, script );
    const Entity hero = Hero( scene, vec3( 0.0f ) );
    Told( scene, hero, script );
    const Entity crate = PhysicsFixture::Crate( scene, "crate", vec3( 0.0f ) );
    scene.Get<RigidBody>( crate ).mKinematic = true;
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 5 );
    CHECK( f.TakeRecorded().size() == 3 );
    world.GetScene().Destroy( crate );
    f.Steps( world, 2 );
    CHECK( f.TakeRecorded() == vector<string>{ "zone -gone" } );
    world.GetScene().Destroy( zone );
    f.Steps( world, 2 );
    CHECK( f.TakeRecorded() == vector<string>{ "hero -gone" } );
}

TEST_CASE( "A trigger with a rigid_body goes with its parent, tells nothing of it, and rays miss it" )
{
    PhysicsFixture f;
    const AssetId script = f.AddScript( "scripts/told.luau", cTold );
    Scene scene;
    const Entity cart = PhysicsFixture::Crate( scene, "cart", vec3( -6.0f, 0.0f, 0.0f ) );
    scene.Get<RigidBody>( cart ).mGravityScale = 0;
    scene.Get<RigidBody>( cart ).mLinearDamping = 0;
    const Entity zone = Zone( scene, "zone", Transform{}, cart );
    scene.Add<RigidBody>( zone );
    Told( scene, zone, script );
    Hero( scene, vec3( 0.0f, 0.0f, 2.0f ) );
    scene.Get<BoxCollider>( zone ).mSize = vec3( 2.0f, 2.0f, 5.0f );
    World world( f.mApp, std::move( scene ) );
    PhysicsWorld& physics = world.Get<PhysicsWorld>();
    f.Steps( world, 1 );
    CHECK_FALSE( physics.TryRaycast( vec3( -6.0f, 5.0f, 2.0f ), vec3( -6.0f, -5.0f, 2.0f ) ) );
    REQUIRE( physics.TrySetVelocity( cart, vec3( 6.0f, 0.0f, 0.0f ) ) );
    f.Steps( world, 60 );
    CHECK( f.TakeRecorded() == vector<string>{ "zone +hero" } );
}

TEST_CASE( "A snapshot keeps who is in a trigger: restored, they do not come in again" )
{
    PhysicsFixture f;
    const AssetId script = f.AddScript( "scripts/told.luau", cTold );
    Scene scene;
    Told( scene, Zone( scene, "zone", Transform{} ), script );
    const Entity hero = Hero( scene, vec3( 0.0f ) );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 5 );
    CHECK( f.TakeRecorded() == vector<string>{ "zone +hero" } );
    const WorldSnapshot snapshot = world.Snapshot();
    world.Restore( snapshot );
    f.Steps( world, 5 );
    CHECK( f.TakeRecorded().empty() );
    world.Get<PhysicsWorld>().TrySetCharacterVelocity( hero, vec3( 6.0f, 0.0f, 0.0f ) );
    f.Steps( world, 60 );
    CHECK( f.TakeRecorded() == vector<string>{ "zone -hero" } );
}

TEST_CASE( "Bodies and characters pass through the layers they ignore, either way round, and meet the rest" )
{
    PhysicsFixture f;
    Scene scene;
    scene.Add<Collision>( PhysicsFixture::Ground( scene ), On( "ground"_n ) );
    const Entity ghost = PhysicsFixture::Crate( scene, "ghost", vec3( 0.0f, 2.0f, 0.0f ) );
    scene.Add<Collision>( ghost, On( "ghost"_n, { "ground"_n } ) );
    const Entity crate = PhysicsFixture::Crate( scene, "crate", vec3( 4.0f, 2.0f, 0.0f ) );
    // The wall ignores the hero, who says nothing of it.
    const Entity wall = PhysicsFixture::Place( scene, "wall", Transform{ .mPosition = { -3.0f, 1.0f, 0.0f } } );
    scene.Add<BoxCollider>( wall, BoxCollider{ .mSize = { 1.0f, 2.0f, 4.0f } } );
    scene.Add<Collision>( wall, On( "gate"_n, { "player"_n } ) );
    const Entity hero = Hero( scene, vec3( -6.0f, 0.0f, 0.0f ) );
    scene.Add<Collision>( hero, On( "player"_n ) );
    World world( f.mApp, std::move( scene ) );
    world.Get<PhysicsWorld>().TrySetCharacterVelocity( hero, vec3( 3.0f, -1.0f, 0.0f ) );
    f.Steps( world, 90 );
    CHECK( PhysicsFixture::PositionOf( world, ghost ).y < -2.0f );
    CHECK( PhysicsFixture::PositionOf( world, crate ).y == doctest::Approx( 0.5f ).epsilon( 0.05 ) );
    CHECK( PhysicsFixture::PositionOf( world, hero ).x > -2.0f );
}

TEST_CASE( "A ray and a sphere miss the layers they are told to, from a script too" )
{
    PhysicsFixture f;
    const AssetId script = f.AddScript( "scripts/look.luau", R"(
function on_fixed_update( self, dt )
    local from, to = vector.create( 0, 5, 0 ), vector.create( 0, -5, 0 )
    local first = physics.raycast( from, to )
    local past = physics.raycast( from, to, { "glass" } )
    record( first.entity.name .. " " .. past.entity.name .. " "
        .. #physics.overlap_sphere( vector.zero, 3, { "glass", "default" } ) )
end
)" );
    Scene scene;
    const Entity ground = PhysicsFixture::Ground( scene );
    Told( scene, ground, script );
    const Entity glass = PhysicsFixture::Place( scene, "glass", Transform{ .mPosition = { 0.0f, 2.0f, 0.0f } } );
    scene.Add<BoxCollider>( glass );
    scene.Add<Collision>( glass, On( "glass"_n ) );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 2 );
    REQUIRE( not f.mRecorded.empty() );
    CHECK( f.mRecorded.back() == "glass ground 0" );
}

TEST_CASE( "A floor grips as its collision says, by itself as a rigid_body does; a part of a body has none" )
{
    const auto slid = []( opt<f32> frictionMaybe ) {
        PhysicsFixture f;
        Scene scene;
        const Entity ground = PhysicsFixture::Ground( scene );
        if ( frictionMaybe )
        {
            Collision collision;
            collision.mFriction = *frictionMaybe;
            scene.Add<Collision>( ground, collision );
        }
        const Entity crate = PhysicsFixture::Crate( scene, "crate", vec3( -8.0f, 0.5f, 0.0f ) );
        World world( f.mApp, std::move( scene ) );
        f.Steps( world, 5 );
        world.Get<PhysicsWorld>().TrySetVelocity( crate, vec3( 5.0f, 0.0f, 0.0f ) );
        f.Steps( world, 120 );
        return PhysicsFixture::PositionOf( world, crate ).x + 8.0f;
    };
    CHECK( slid( 0.0f ) > slid( nullopt ) + 2.0f );
    CHECK( slid( 1.0f ) < slid( nullopt ) - 0.3f );
    // v² / 2μg, two bodies of a half: 2.5 metres.
    CHECK( slid( nullopt ) == doctest::Approx( 2.5f ).epsilon( 0.15 ) );

    PhysicsFixture f;
    Scene scene;
    const Entity crate = PhysicsFixture::Crate( scene, "crate", vec3( 0.0f ) );
    const Entity lid = PhysicsFixture::Place( scene, "lid", Transform{}, crate );
    scene.Add<BoxCollider>( lid );
    scene.Add<Collision>( lid );
    const LogWatch log;
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 1 );
    CHECK(
        log.Saw( LogLevel::Warning, { "/crate/lid: collision is not heard on a part of a body: it goes on /crate" } ) );
}

TEST_CASE( "At any frame rate a falling body is drawn smoothly, and a script reads it where it is drawn" )
{
    PhysicsFixture f;
    const AssetId script = f.AddScript( "scripts/watch.luau", R"(
function on_update( self, dt )
    record( string.format( "%.4f", self.entity.transform.position.x ) )
end
)" );
    Scene scene;
    const Entity crate = PhysicsFixture::Crate( scene, "crate", vec3( 0.0f ) );
    scene.Get<RigidBody>( crate ).mGravityScale = 0;
    scene.Get<RigidBody>( crate ).mLinearDamping = 0;
    Told( scene, crate, script );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 2 );
    REQUIRE( world.Get<PhysicsWorld>().TrySetVelocity( crate, vec3( 6.0f, 0.0f, 0.0f ) ) );
    // 144 frames a second over 60 steps: each frame goes as far as the last.
    for ( int frame = 0; frame < 20; ++frame )
        world.Frame( 1.0 / 144 );
    f.mRecorded.clear();
    vector<f32> drawn;
    for ( int frame = 0; frame < 60; ++frame )
    {
        world.Frame( 1.0 / 144 );
        drawn.push_back( world.GetScene().Get<WorldTransform>( crate ).mMatrix[3].x );
    }
    for ( size_t frame = 1; frame < drawn.size(); ++frame )
        CHECK( drawn[frame] - drawn[frame - 1] == doctest::Approx( 6.0f / 144 ).epsilon( 0.02 ) );
    CHECK( f.mRecorded.back() == format( "{:.4f}", drawn.back() ) );
}
