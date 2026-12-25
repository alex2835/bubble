// The navigation module: the ground found from the colliders that stand
// still, paths over it, agents that walk them round walls and each other, an
// obstacle that comes and goes, what scripts reach, and a world's snapshot
// that plays on the same.
#include "bubble/navigation/navigation.hpp"
#include "bubble/render/scatter.hpp"
#include "bubble/types/algorithm.hpp"
#include "physics/physics_fixture.hpp"

using namespace bubble;
using namespace bubble::test;

namespace
{
struct NavigationFixture : PhysicsFixture
{
    NavigationFixture()
        : PhysicsFixture( []( App& app, AssetRegistry& assets ) {
              app.AddModule( ScatterModule( assets ) );
              app.AddModule( NavigationModule( assets ) );
          } )
    {
    }

    // The fixture's floor, 20 across, and a navmesh over it.
    static Entity Level( Scene& scene )
    {
        Ground( scene );
        const Entity navmesh = Place( scene, "navmesh", Transform{} );
        scene.Add<Navmesh>( navmesh, Navmesh{ .mSize = { 20.0f, 8.0f, 20.0f }, .mIgnores = {} } );
        return navmesh;
    }

    static Entity Wall( Scene& scene, string_view name, vec3 position, vec3 size )
    {
        const Entity wall = Place( scene, name, Transform{ .mPosition = position } );
        scene.Add<BoxCollider>( wall, BoxCollider{ .mSize = size } );
        return wall;
    }

    static Entity Agent( Scene& scene, string_view name, vec3 position )
    {
        const Entity agent = Place( scene, name, Transform{ .mPosition = position } );
        scene.Add<NavAgent>( agent );
        return agent;
    }

    // Until it is there, or a number of steps is up.
    u32 Walk( World& world, Entity agent, u32 most )
    {
        for ( u32 step = 0; step < most; ++step )
        {
            Steps( world, 1 );
            if ( not world.Get<NavigationWorld>().TryAgent( agent )->mMoving )
                return step;
        }
        return most;
    }
};

f32 LengthOf( const NavPath& path )
{
    f32 length = 0;
    for ( size_t at = 1; at < path.mPoints.size(); ++at )
        length += glm::length( path.mPoints[at] - path.mPoints[at - 1] );
    return length;
}
}

TEST_CASE( "A path goes round a wall, a body's radius from its end, and straight where nothing is in the way" )
{
    NavigationFixture f;
    Scene scene;
    NavigationFixture::Level( scene );
    // From the west edge to x = 4, across the way.
    NavigationFixture::Wall( scene, "wall", vec3( -3.0f, 1.5f, 0.0f ), vec3( 14.0f, 3.0f, 0.5f ) );
    World world( f.mApp, std::move( scene ) );
    NavigationWorld& navigation = world.Get<NavigationWorld>();

    const auto straightMaybe = navigation.TryFindPath( vec3( -5.0f, 0.0f, 5.0f ), vec3( 5.0f, 0.0f, 5.0f ) );
    REQUIRE( straightMaybe );
    CHECK( straightMaybe->mWhole );
    CHECK( LengthOf( *straightMaybe ) == doctest::Approx( 10.0f ).epsilon( 0.01 ) );

    const auto roundMaybe = navigation.TryFindPath( vec3( 0.0f, 0.0f, 3.0f ), vec3( 0.0f, 0.0f, -3.0f ) );
    REQUIRE( roundMaybe );
    CHECK( roundMaybe->mWhole );
    CHECK( LengthOf( *roundMaybe ) > 9.0f );
    const f32 farthest = ranges::max( roundMaybe->mPoints, {}, &vec3::x ).x;
    CHECK( farthest > 4.3f );
    CHECK( farthest < 5.0f );
    // On the floor, not on the wall.
    for ( const vec3 point : roundMaybe->mPoints )
        CHECK( abs( point.y ) < 0.15f );
}

TEST_CASE( "What cannot be reached: a path as near as there is a way, and none from off the ground" )
{
    NavigationFixture f;
    Scene scene;
    NavigationFixture::Level( scene );
    // A roof 3 up on a solid block: ground, but no way there.
    NavigationFixture::Wall( scene, "block", vec3( 0.0f, 1.5f, -5.0f ), vec3( 5.0f, 3.0f, 5.0f ) );
    World world( f.mApp, std::move( scene ) );
    NavigationWorld& navigation = world.Get<NavigationWorld>();

    const auto roofMaybe = navigation.TryFindPath( vec3( 0.0f, 0.0f, 5.0f ), vec3( 0.0f, 3.0f, -5.0f ) );
    REQUIRE( roofMaybe );
    CHECK_FALSE( roofMaybe->mWhole );
    // At the block's foot, whichever side of it.
    CHECK( glm::length( roofMaybe->mPoints.back() - vec3( 0.0f, 0.0f, -5.0f ) ) < 3.5f );
    CHECK_FALSE( navigation.TryFindPath( vec3( 0.0f, 0.0f, 5.0f ), vec3( 30.0f, 0.0f, 0.0f ) ) );
    // Inside the block is no room: the nearest ground is past its side.
    const auto nearestMaybe = navigation.TryNearest( vec3( 2.0f, 0.0f, -5.0f ), 1.4f );
    REQUIRE( nearestMaybe );
    CHECK( nearestMaybe->x > 2.8f );
}

TEST_CASE( "Steps and slopes are climbed as high as the navmesh says, a low ceiling is not gone under" )
{
    NavigationFixture f;
    Scene scene;
    NavigationFixture::Ground( scene );
    const Entity place = NavigationFixture::Place( scene, "navmesh", Transform{} );
    scene.Add<Navmesh>( place, Navmesh{ .mSize = { 20.0f, 8.0f, 20.0f }, .mIgnores = {} } );
    // Three platforms: a step up, too high a step, and one with a ramp.
    NavigationFixture::Wall( scene, "low", vec3( -6.0f, 0.15f, 0.0f ), vec3( 3.0f, 0.3f, 3.0f ) );
    NavigationFixture::Wall( scene, "high", vec3( 0.0f, 0.4f, 0.0f ), vec3( 3.0f, 0.8f, 3.0f ) );
    NavigationFixture::Wall( scene, "ramped", vec3( 6.0f, 0.75f, -3.0f ), vec3( 3.0f, 1.5f, 3.0f ) );
    // 1.5 up over 4 along: 20 degrees, from the ground to the platform's top.
    const Entity ramp = NavigationFixture::Place(
        scene, "ramp", Transform{ .mPosition = { 6.0f, 0.7f, 0.4f }, .mRotation = { 0.3588f, 0.0f, 0.0f } } );
    scene.Add<BoxCollider>( ramp, BoxCollider{ .mSize = { 3.0f, 0.1f, 4.4f } } );
    // A slab over the floor, its underside 1.2 up.
    NavigationFixture::Wall( scene, "slab", vec3( 0.0f, 1.3f, 7.0f ), vec3( 4.0f, 0.2f, 4.0f ) );
    World world( f.mApp, std::move( scene ) );
    NavigationWorld& navigation = world.Get<NavigationWorld>();

    const vec3 start( -3.0f, 0.0f, 3.5f );
    const auto wayTo = [&]( vec3 to ) {
        const auto pathMaybe = navigation.TryFindPath( start, to );
        return pathMaybe and pathMaybe->mWhole and abs( pathMaybe->mPoints.back().y - to.y ) < 0.2f and
               glm::length( pathMaybe->mPoints.back() - to ) < 0.5f;
    };
    CHECK( wayTo( vec3( -6.0f, 0.3f, 0.0f ) ) );
    CHECK_FALSE( wayTo( vec3( 0.0f, 0.8f, 0.0f ) ) );
    CHECK( wayTo( vec3( 6.0f, 1.5f, -3.0f ) ) );
    CHECK_FALSE( wayTo( vec3( 0.0f, 0.0f, 7.0f ) ) );
}

TEST_CASE( "An agent goes round a wall to its target, turned the way it goes, and its script hears it arrive" )
{
    NavigationFixture f;
    const AssetId script = f.AddScript( "scripts/walker.luau", R"(
function on_start( self )
    self.entity.nav_agent:go_to( vector.create( 0, 0, -3 ) )
end

function on_arrive( self, reached )
    record( reached and "there" or "not there" )
end
)" );
    Scene scene;
    NavigationFixture::Level( scene );
    NavigationFixture::Wall( scene, "wall", vec3( -3.0f, 1.5f, 0.0f ), vec3( 14.0f, 3.0f, 0.5f ) );
    const Entity agent = NavigationFixture::Agent( scene, "agent", vec3( 0.0f, 0.0f, 3.0f ) );
    scene.Add<Script>( agent, Script{ .mAsset = script, .mProps = Value( Value::Record{} ) } );
    World world( f.mApp, std::move( scene ) );

    f.Steps( world, 30 );
    // East first, to the wall's end: -Z turned to +X is -90 degrees.
    const Transform& transform = world.GetScene().Get<Transform>( agent );
    CHECK( transform.mPosition.x > 0.5f );
    CHECK( transform.mRotation.y < -0.8f );
    for ( u32 step = 0; step < 300 and f.mRecorded.empty(); ++step )
    {
        f.Steps( world, 1 );
        // Never through the wall, nor nearer to it than a body's radius, but
        // for a square's rounding.
        const vec3 at = NavigationFixture::PositionOf( world, agent );
        const vec2 past( max( abs( at.x + 3.0f ) - 7.0f, 0.0f ), max( abs( at.z ) - 0.25f, 0.0f ) );
        CHECK( glm::length( past ) > 0.3f );
        CHECK( abs( at.y ) < 0.01f );
    }
    CHECK( f.TakeRecorded() == vector<string>{ "there" } );
    CHECK( glm::length( NavigationFixture::PositionOf( world, agent ) - vec3( 0.0f, 0.0f, -3.0f ) ) < 0.12f );
    f.Steps( world, 30 );
    CHECK( f.TakeRecorded().empty() );
}

TEST_CASE( "An agent with a character_controller walks by it, up a step and falling to the ground first" )
{
    NavigationFixture f;
    Scene scene;
    NavigationFixture::Level( scene );
    NavigationFixture::Wall( scene, "low", vec3( 5.0f, 0.15f, 0.0f ), vec3( 4.0f, 0.3f, 4.0f ) );
    const Entity agent = NavigationFixture::Agent( scene, "agent", vec3( -4.0f, 1.0f, 0.0f ) );
    scene.Add<CharacterController>( agent );
    World world( f.mApp, std::move( scene ) );
    REQUIRE( world.Get<NavigationWorld>().TryGoTo( agent, vec3( 5.0f, 0.3f, 0.0f ) ) );
    CHECK( f.Walk( world, agent, 400 ) < 300 );
    const vec3 at = NavigationFixture::PositionOf( world, agent );
    CHECK( glm::length( vec2( at.x - 5.0f, at.z ) ) < 0.15f );
    CHECK( at.y == doctest::Approx( 0.3f ).epsilon( 0.05 ) );
    CHECK( world.Get<PhysicsWorld>().TryCharacter( agent )->mOnGround );
}

TEST_CASE( "Two agents head on pass each other without going through" )
{
    NavigationFixture f;
    Scene scene;
    NavigationFixture::Level( scene );
    const Entity first = NavigationFixture::Agent( scene, "first", vec3( -6.0f, 0.0f, 0.0f ) );
    const Entity second = NavigationFixture::Agent( scene, "second", vec3( 6.0f, 0.0f, 0.0f ) );
    World world( f.mApp, std::move( scene ) );
    NavigationWorld& navigation = world.Get<NavigationWorld>();
    REQUIRE( navigation.TryGoTo( first, vec3( 6.0f, 0.0f, 0.0f ) ) );
    REQUIRE( navigation.TryGoTo( second, vec3( -6.0f, 0.0f, 0.0f ) ) );
    f32 nearest = 100.0f;
    for ( u32 step = 0; step < 400; ++step )
    {
        f.Steps( world, 1 );
        nearest = min( nearest, glm::length( NavigationFixture::PositionOf( world, first ) -
                                             NavigationFixture::PositionOf( world, second ) ) );
    }
    CHECK( nearest > 0.6f );
    CHECK( glm::length( NavigationFixture::PositionOf( world, first ) - vec3( 6.0f, 0.0f, 0.0f ) ) < 0.15f );
    CHECK( glm::length( NavigationFixture::PositionOf( world, second ) - vec3( -6.0f, 0.0f, 0.0f ) ) < 0.15f );
}

TEST_CASE( "A crowd told to the same place gathers round it and stops" )
{
    NavigationFixture f;
    Scene scene;
    NavigationFixture::Level( scene );
    vector<Entity> agents;
    for ( u32 at = 0; at < 12; ++at )
        agents.push_back( NavigationFixture::Agent(
            scene, "agent",
            vec3( static_cast<f32>( at % 4 ) * 1.2f - 8.0f, 0.0f, static_cast<f32>( at / 4 ) * 1.2f - 1.0f ) ) );
    World world( f.mApp, std::move( scene ) );
    NavigationWorld& navigation = world.Get<NavigationWorld>();
    for ( const Entity agent : agents )
        REQUIRE( navigation.TryGoTo( agent, vec3( 5.0f, 0.0f, 0.0f ) ) );
    f.Steps( world, 900 );
    for ( const Entity agent : agents )
    {
        CHECK_FALSE( navigation.TryAgent( agent )->mMoving );
        CHECK( glm::length( NavigationFixture::PositionOf( world, agent ) - vec3( 5.0f, 0.0f, 0.0f ) ) < 4.0f );
    }
}

TEST_CASE( "An agent pushed off its navmesh: a hair over the edge it goes on, farther off it says it is lost" )
{
    NavigationFixture f;
    const AssetId script = f.AddScript( "scripts/told.luau", R"(
function on_arrive( self, reached )
    record( reached and "there" or "not there" )
end
)" );
    Scene scene;
    // The floor goes on past the navmesh's box.
    NavigationFixture::Ground( scene );
    const Entity navmesh = NavigationFixture::Place( scene, "navmesh", Transform{} );
    scene.Add<Navmesh>( navmesh, Navmesh{ .mSize = { 10.0f, 8.0f, 10.0f }, .mIgnores = {} } );
    const Entity agent = NavigationFixture::Agent( scene, "agent", vec3( 4.5f, 0.0f, 4.0f ) );
    scene.Add<Script>( agent, Script{ .mAsset = script, .mProps = Value( Value::Record{} ) } );
    World world( f.mApp, std::move( scene ) );
    NavigationWorld& navigation = world.Get<NavigationWorld>();
    const auto put = [&]( f32 x ) {
        world.GetScene().Get<Transform>( agent ).mPosition.x = x;
        world.PutThere( agent );
    };

    REQUIRE( navigation.TryGoTo( agent, vec3( 4.0f, 0.0f, -4.0f ) ) );
    f.Steps( world, 20 );
    put( 5.00001f );
    f.Walk( world, agent, 300 );
    CHECK( f.TakeRecorded() == vector<string>{ "there" } );

    REQUIRE( navigation.TryGoTo( agent, vec3( 4.0f, 0.0f, 4.0f ) ) );
    f.Steps( world, 20 );
    put( 8.0f );
    {
        const LogWatch log;
        f.Walk( world, agent, 300 );
        CHECK( log.Saw( LogLevel::Warning, { "nav_agent: on no navmesh, there is no way from here" } ) );
    }
    CHECK( f.TakeRecorded() == vector<string>{ "not there" } );
}

TEST_CASE( "A wall that comes, moves or goes changes the ways round it, and an agent on its way finds another" )
{
    NavigationFixture f;
    Scene scene;
    const Entity navmesh = NavigationFixture::Level( scene );
    // The way through is at x > 4.
    const Entity wall = NavigationFixture::Wall( scene, "wall", vec3( -3.0f, 1.5f, 0.0f ), vec3( 14.0f, 3.0f, 0.5f ) );
    const Entity agent = NavigationFixture::Agent( scene, "agent", vec3( 0.0f, 0.0f, 4.0f ) );
    World world( f.mApp, std::move( scene ) );
    NavigationWorld& navigation = world.Get<NavigationWorld>();
    CHECK_FALSE( navigation.EdgesOf( navmesh ).empty() );
    REQUIRE( navigation.TryGoTo( agent, vec3( 0.0f, 0.0f, -4.0f ) ) );
    f.Steps( world, 40 );
    CHECK( NavigationFixture::PositionOf( world, agent ).x > 0.5f );

    // Slid over: the way through is at x < -4 now.
    const ComponentTypes& types = f.mApp.GetComponentTypes();
    REQUIRE( types.TrySetField( world.GetScene(), wall, *types.TryFind( "transform"_n ),
                                *FieldPath::TryParse( "position" ), MetaAny( vec3( 3.0f, 1.5f, 0.0f ) ) ) );
    CHECK( f.Walk( world, agent, 800 ) < 700 );
    CHECK( glm::length( NavigationFixture::PositionOf( world, agent ) - vec3( 0.0f, 0.0f, -4.0f ) ) < 0.15f );

    world.GetScene().Destroy( wall );
    f.Steps( world, 1 );
    const auto pathMaybe = navigation.TryFindPath( vec3( 0.0f, 0.0f, 4.0f ), vec3( 0.0f, 0.0f, -4.0f ) );
    REQUIRE( pathMaybe );
    CHECK( LengthOf( *pathMaybe ) == doctest::Approx( 8.0f ).epsilon( 0.02 ) );
}

TEST_CASE( "A nav_obstacle is in the way while it lies still, other moving bodies never are" )
{
    NavigationFixture f;
    Scene scene;
    NavigationFixture::Level( scene );
    NavigationFixture::Wall( scene, "left", vec3( -5.5f, 1.5f, 0.0f ), vec3( 9.0f, 3.0f, 0.5f ) );
    NavigationFixture::Wall( scene, "right", vec3( 5.5f, 1.5f, 0.0f ), vec3( 9.0f, 3.0f, 0.5f ) );
    const Entity door = NavigationFixture::Wall( scene, "door", vec3( 0.0f, 1.5f, 0.0f ), vec3( 2.0f, 3.0f, 0.3f ) );
    scene.Add<RigidBody>( door ).mKinematic = true;
    World world( f.mApp, std::move( scene ) );
    NavigationWorld& navigation = world.Get<NavigationWorld>();
    const auto through = [&] {
        const auto pathMaybe = navigation.TryFindPath( vec3( 0.0f, 0.0f, 4.0f ), vec3( 0.0f, 0.0f, -4.0f ) );
        return pathMaybe and pathMaybe->mWhole;
    };
    f.Steps( world, 1 );
    CHECK( through() );
    world.GetScene().Add<NavObstacle>( door );
    f.Steps( world, 1 );
    CHECK_FALSE( through() );

    // Up it goes; the way is free as soon as it moves off.
    for ( u32 step = 0; step < 60; ++step )
    {
        world.GetScene().Get<Transform>( door ).mPosition.y += 0.05f;
        f.Steps( world, 1 );
    }
    CHECK( through() );
    f.Steps( world, 30 );
    CHECK( through() );
    world.GetScene().Get<Transform>( door ).mPosition.y = 1.5f;
    f.Steps( world, 5 );
    CHECK( through() );
    f.Steps( world, 20 );
    CHECK_FALSE( through() );
}

TEST_CASE( "The ground of a model is found once the model is in, and a layer ignored is not there" )
{
    NavigationFixture f;
    const AssetId plane = f.AddModel( "models/plane.glb", MakePlane( 20.0f ) );
    Scene scene;
    const Entity floor = NavigationFixture::Place( scene, "floor", Transform{} );
    scene.Add<MeshCollider>( floor, MeshCollider{ .mModel = plane } );
    const Entity navmesh = NavigationFixture::Place( scene, "navmesh", Transform{} );
    scene.Add<Navmesh>( navmesh, Navmesh{ .mSize = { 20.0f, 8.0f, 20.0f }, .mIgnores = { "glass"_n } } );
    const Entity glass = NavigationFixture::Wall( scene, "glass", vec3( 0.0f, 1.5f, 0.0f ), vec3( 20.0f, 3.0f, 0.5f ) );
    scene.Add<Collision>( glass ).mLayer = "glass"_n;
    const Entity agent = NavigationFixture::Agent( scene, "agent", vec3( 0.0f, 0.0f, 4.0f ) );
    World world( f.mApp, std::move( scene ) );
    REQUIRE( world.Get<NavigationWorld>().TryGoTo( agent, vec3( 0.0f, 0.0f, -4.0f ) ) );
    CHECK( f.Walk( world, agent, 300 ) < 250 );
    CHECK( glm::length( NavigationFixture::PositionOf( world, agent ) - vec3( 0.0f, 0.0f, -4.0f ) ) < 0.15f );
}

TEST_CASE( "Scripts ask for paths, the nearest ground and places to wander to, and steer an agent themselves" )
{
    NavigationFixture f;
    const AssetId script = f.AddScript( "scripts/asker.luau", R"(
function on_start( self )
    local path = navigation.find_path( vector.create( 0, 0, 5 ), vector.create( 0, 0, -5 ) )
    record( path and tostring( #path ) or "none" )
    record( navigation.find_path( vector.create( 0, 0, 5 ), vector.create( 50, 0, 0 ) ) and "path" or "none" )
    local near = navigation.nearest( vector.create( 0, 1, 0 ) )
    record( near and string.format( "%.0f", near.y ) or "none" )
    record( navigation.nearest( vector.create( 50, 0, 0 ), 2 ) and "ground" or "none" )
    for _ = 1, 20 do
        local at = navigation.random_point( vector.create( 0, 0, 0 ), 4 )
        if not at or vector.magnitude( at ) > 4.01 then
            record( "off" )
        end
    end
    self.entity.nav_agent:go_to( vector.create( 5, 0, 0 ) )
    record( tostring( self.entity.nav_agent.moving ) )
end

function on_fixed_update( self, dt )
    self.entity.transform.position += self.entity.nav_agent.velocity * dt
    if self.entity.nav_agent.moving and self.entity.nav_agent.remaining < 1 then
        self.entity.nav_agent:stop()
        record( "stopped" )
    end
end
)" );
    Scene scene;
    NavigationFixture::Level( scene );
    const Entity agent = NavigationFixture::Agent( scene, "agent", vec3( 0.0f ) );
    scene.Get<NavAgent>( agent ).mMove = false;
    scene.Add<Script>( agent, Script{ .mAsset = script, .mProps = Value( Value::Record{} ) } );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 200 );
    CHECK( f.TakeRecorded() == vector<string>{ "2", "none", "0", "none", "true", "stopped" } );
    CHECK( NavigationFixture::PositionOf( world, agent ).x == doctest::Approx( 4.2f ).epsilon( 0.1 ) );
}

TEST_CASE( "What cannot be is said in the log: a navmesh too large, an agent off it, one whose collider stays" )
{
    NavigationFixture f;
    Scene scene;
    const Entity vast = NavigationFixture::Place( scene, "vast", Transform{} );
    scene.Add<Navmesh>( vast, Navmesh{ .mSize = { 5000.0f, 10.0f, 5000.0f }, .mIgnores = {} } );
    const Entity lost = NavigationFixture::Agent( scene, "lost", vec3( 0.0f ) );
    scene.Add<SphereCollider>( lost );
    const LogWatch log;
    World world( f.mApp, std::move( scene ) );
    REQUIRE( world.Get<NavigationWorld>().TryGoTo( lost, vec3( 5.0f, 0.0f, 0.0f ) ) );
    f.Steps( world, 150 );
    CHECK( log.Saw( LogLevel::Error,
                    { "/vast: navmesh: 5000 x 5000 m by squares of 0.2 m is", "make size smaller or cell larger" } ) );
    CHECK( log.Saw( LogLevel::Warning, { "/lost: nav_agent: on no navmesh" } ) );
    CHECK( log.Saw( LogLevel::Error, { "/lost: nav_agent: its collider stands still while it walks" } ) );
    CHECK_FALSE( world.Get<NavigationWorld>().TryAgent( lost )->mMoving );
}

TEST_CASE( "A snapshot's agents go on as they did, here and in another world" )
{
    NavigationFixture f;
    const auto level = [] {
        Scene scene;
        NavigationFixture::Level( scene );
        NavigationFixture::Wall( scene, "wall", vec3( -3.0f, 1.5f, 0.0f ), vec3( 14.0f, 3.0f, 0.5f ) );
        const Entity crate = NavigationFixture::Crate( scene, "crate", vec3( 6.0f, 0.6f, 1.5f ) );
        scene.Add<NavObstacle>( crate );
        for ( u32 at = 0; at < 6; ++at )
        {
            const Entity agent = NavigationFixture::Agent(
                scene, "agent", vec3( static_cast<f32>( at ) * 1.1f - 5.0f, 0.0f, 3.0f + static_cast<f32>( at % 2 ) ) );
            if ( at % 2 == 0 )
                scene.Add<CharacterController>( agent );
        }
        return scene;
    };
    World world( f.mApp, level() );
    const vector<Entity> agents = world.GetScene().EntitiesWith<NavAgent>();
    for ( const Entity agent : agents )
        REQUIRE( world.Get<NavigationWorld>().TryGoTo( agent, vec3( 0.0f, 0.0f, -4.0f ) ) );
    f.Steps( world, 70 );
    const WorldSnapshot snapshot = world.Snapshot();
    const auto positions = [&]( World& of ) {
        vector<vec3> at;
        for ( const Entity agent : agents )
            at.push_back( NavigationFixture::PositionOf( of, agent ) );
        return at;
    };
    f.Steps( world, 200 );
    const vector<vec3> after = positions( world );

    world.Restore( snapshot );
    f.Steps( world, 200 );
    CHECK( positions( world ) == after );

    World other( f.mApp, Scene() );
    other.Restore( snapshot );
    f.Steps( other, 200 );
    CHECK( positions( other ) == after );
}

TEST_CASE( "A path goes round a scatter's trunks" )
{
    NavigationFixture f;
    Scene scene;
    NavigationFixture::Level( scene );
    // One tree in the middle of a strip that is all its ground: a square of
    // the grid is as large as the strip.
    const Entity strip = PhysicsFixture::Place( scene, "strip", Transform{ .mPosition = { 0.0f, 0.0f, 0.0f } } );
    scene.Add<Model>( strip,
                      Model{ .mAsset = f.AddModel( "strip.obj", MakePlane( 14.0f ) ), .mMaterials = {}, .mTint = {} } );
    scene.Add<Scatter>( strip, Scatter{ .mModels = { f.AddModel( "tree.obj", MakeBox( vec3( 1.0f, 6.0f, 1.0f ) ) ) },
                                        .mDensity = 4.0f,
                                        .mMinScale = 1.0f,
                                        .mMaxScale = 1.0f,
                                        .mTrunk = 0.5f } );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 5 );
    const ScatterLayout& layout = *world.GetScene().Get<ScatterRuntime>( strip ).mLayout;
    REQUIRE_FALSE( layout.mTrunks.empty() );
    // Straight through the first of them that has room about it.
    const vec3 trunk( layout.mTrunks[0].first );
    const auto pathMaybe =
        world.Get<NavigationWorld>().TryFindPath( trunk + vec3( 0.0f, 0.0f, -1.5f ), trunk + vec3( 0.0f, 0.0f, 1.5f ) );
    REQUIRE( pathMaybe );
    CHECK( LengthOf( *pathMaybe ) > 3.1f );
    f32 nearest = 100.0f;
    for ( size_t at = 1; at < pathMaybe->mPoints.size(); ++at )
        for ( const f32 along : { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f } )
        {
            const vec3 point = glm::mix( pathMaybe->mPoints[at - 1], pathMaybe->mPoints[at], along );
            nearest = min( nearest, glm::length( vec2( point.x - trunk.x, point.z - trunk.z ) ) );
        }
    CHECK( nearest > 0.5f );
}
