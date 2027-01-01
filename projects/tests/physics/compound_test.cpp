// A body of several shapes: the colliders under a rigid_body, each where its
// transform puts it, and a convex hull of a model, which moves where a mesh
// cannot.
#include "bubble/render/scatter.hpp"
#include "physics/physics_fixture.hpp"

using namespace bubble;
using namespace bubble::test;

namespace
{
// A rigid_body with no shape of its own over two balls a unit either side.
Entity Dumbbell( Scene& scene, vec3 position )
{
    const Entity bar = PhysicsFixture::Place( scene, "dumbbell", Transform{ .mPosition = position } );
    scene.Add<RigidBody>( bar );
    for ( const f32 side : { -1.0f, 1.0f } )
    {
        const Entity ball = PhysicsFixture::Place( scene, side < 0.0f ? "left" : "right",
                                                   Transform{ .mPosition = { side, 0.0f, 0.0f } }, bar );
        scene.Add<SphereCollider>( ball );
    }
    return bar;
}

Entity Child( World& world, string_view path )
{
    return *TryResolve( world.GetScene(), EntityPath{ *Text::TryFrom( path ) } );
}
}

TEST_CASE( "The colliders under a rigid_body are one body, resting on them all, its parts no bodies of their own" )
{
    PhysicsFixture f;
    Scene scene;
    PhysicsFixture::Ground( scene );
    const Entity bar = Dumbbell( scene, vec3( 0.0f, 3.0f, 0.0f ) );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 180 );

    const Transform& resting = world.GetScene().Get<Transform>( bar );
    CHECK( resting.mPosition.y == doctest::Approx( 0.5f ).epsilon( 0.02 ) );
    // Level on both balls, not rolled off one.
    CHECK( glm::abs( resting.mRotation.z ) < 0.01f );
    PhysicsWorld& physics = world.Get<PhysicsWorld>();
    CHECK( physics.TryVelocity( bar ) );
    CHECK_FALSE( physics.TryVelocity( Child( world, "/dumbbell/left" ) ) );
    // A ray at a ball hits the body it is part of.
    const auto hitMaybe = physics.TryRaycast( vec3( 1.0f, 5.0f, 0.0f ), vec3( 1.0f, -5.0f, 0.0f ) );
    REQUIRE( hitMaybe );
    CHECK( hitMaybe->mEntity == bar );
    CHECK( hitMaybe->mPoint.y == doctest::Approx( 1.0f ).epsilon( 0.02 ) );
}

TEST_CASE( "A body's weight is where its parts are: one off to the side falls straight, not about the origin" )
{
    PhysicsFixture f;
    Scene scene;
    PhysicsFixture::Ground( scene );
    const Entity body = PhysicsFixture::Place( scene, "body", Transform{ .mPosition = { 0.0f, 2.0f, 0.0f } } );
    scene.Add<RigidBody>( body );
    const Entity block = PhysicsFixture::Place( scene, "block", Transform{ .mPosition = { 3.0f, 0.0f, 0.0f } }, body );
    scene.Add<BoxCollider>( block );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 180 );

    const Transform& resting = world.GetScene().Get<Transform>( body );
    CHECK( resting.mPosition.x == doctest::Approx( 0.0f ).epsilon( 0.02 ) );
    CHECK( resting.mPosition.y == doctest::Approx( 0.5f ).epsilon( 0.02 ) );
    CHECK( glm::length( resting.mRotation ) < 0.01f );
}

TEST_CASE( "A part changed or moved makes its body again; a rigid_body taken away leaves each collider its own" )
{
    PhysicsFixture f;
    Scene scene;
    PhysicsFixture::Ground( scene );
    const Entity bar = Dumbbell( scene, vec3( 0.0f, 0.5f, 0.0f ) );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 60 );
    const ComponentTypes& types = f.mApp.GetComponentTypes();
    const Entity left = Child( world, "/dumbbell/left" );

    // The balls twice as large: it rests a unit high.
    for ( const Entity ball : { left, Child( world, "/dumbbell/right" ) } )
        REQUIRE( types.TrySetField( world.GetScene(), ball, *types.TryFind( "sphere_collider"_n ),
                                    *FieldPath::TryParse( "radius" ), MetaAny( 1.0f ) ) );
    f.Steps( world, 120 );
    CHECK( PhysicsFixture::PositionOf( world, bar ).y == doctest::Approx( 1.0f ).epsilon( 0.02 ) );

    // One ball lifted within the body: the body tips onto it no more - it
    // rests on the lower ball and the bar's end.
    REQUIRE( types.TrySetField( world.GetScene(), left, *types.TryFind( "transform"_n ),
                                *FieldPath::TryParse( "position" ), MetaAny( vec3( -1.0f, 4.0f, 0.0f ) ) ) );
    f.Steps( world, 1 );
    const auto hitMaybe = world.Get<PhysicsWorld>().TryRaycast( vec3( -1.0f, 9.0f, 0.0f ), vec3( -1.0f, 0.0f, 0.0f ) );
    REQUIRE( hitMaybe );
    CHECK( hitMaybe->mEntity == bar );
    CHECK( hitMaybe->mPoint.y > 5.0f );

    // No rigid_body: two balls standing where they are, each a body.
    world.GetScene().Remove<RigidBody>( bar );
    f.Steps( world, 1 );
    const auto standingMaybe =
        world.Get<PhysicsWorld>().TryRaycast( vec3( -1.0f, 9.0f, 0.0f ), vec3( -1.0f, 0.0f, 0.0f ) );
    REQUIRE( standingMaybe );
    CHECK( standingMaybe->mEntity == left );
}

TEST_CASE( "A body whose collider's model still loads remembers how it is thrown, and flies so once it is in" )
{
    PhysicsFixture f;
    World world( f.mApp, Scene() );
    Scene& scene = world.GetScene();
    const AssetId ball = f.AddModel( "models/ball.glb", MakeSphere( 0.5f ) );
    PhysicsWorld& physics = world.Get<PhysicsWorld>();
    const Entity rock = f.Place( scene, "rock", Transform{ .mPosition = { 0.0f, 50.0f, 0.0f } } );
    scene.Add<ConvexCollider>( rock, ConvexCollider{ .mModel = ball } );
    scene.Add<RigidBody>( rock, RigidBody{ .mMass = 2.0f } );
    // Its model is not in: no body yet, but one is on its way.
    CHECK( physics.TryVelocity( rock ) == vec3( 0.0f ) );
    CHECK( physics.TrySetVelocity( rock, { 3.0f, 0.0f, 0.0f } ) );
    CHECK( physics.TryAddImpulse( rock, { 0.0f, 0.0f, 4.0f } ) );
    CHECK( physics.TrySetAngularVelocity( rock, { 0.0f, 1.0f, 0.0f } ) );
    CHECK( physics.TryVelocity( rock ) == vec3( 3.0f, 0.0f, 2.0f ) );
    f.Steps( world, 30 );
    const vec3 at = f.PositionOf( world, rock );
    CHECK( at.x > 1.3f );
    CHECK( at.z > 0.85f );
    CHECK( at.y < 49.5f );
    CHECK( physics.TryAngularVelocity( rock )->y > 0.8f );
    // What never moves has no velocity to wait for.
    const Entity wall = f.Place( scene, "wall", Transform{} );
    scene.Add<ConvexCollider>( wall, ConvexCollider{ .mModel = f.AddModel( "models/wall.glb", MakeSphere( 1.0f ) ) } );
    CHECK_FALSE( physics.TrySetVelocity( wall, vec3( 1.0f ) ) );
}

TEST_CASE(
    "A convex collider wraps a model's points and falls with its rigid_body; a mesh in a moving body is left out" )
{
    PhysicsFixture f;
    const AssetId ball = f.AddModel( "models/ball.glb", MakeSphere( 0.5f ) );
    const AssetId plane = f.AddModel( "models/plane.glb", MakePlane( 2.0f ) );
    Scene scene;
    PhysicsFixture::Ground( scene );
    const Entity rock = PhysicsFixture::Place( scene, "rock", Transform{ .mPosition = { 0.0f, 3.0f, 0.0f } } );
    scene.Add<ConvexCollider>( rock, ConvexCollider{ .mModel = ball } );
    scene.Add<RigidBody>( rock );
    const Entity sheet = PhysicsFixture::Place( scene, "sheet", Transform{}, rock );
    scene.Add<MeshCollider>( sheet, MeshCollider{ .mModel = plane } );
    const LogWatch log;
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 180 );

    CHECK( PhysicsFixture::PositionOf( world, rock ).y == doctest::Approx( 0.5f ).epsilon( 0.03 ) );
    CHECK(
        log.Saw( LogLevel::Error,
                 { "/rock/sheet: a mesh_collider never moves: left out of /rock's body - a convex_collider moves" } ) );
}

TEST_CASE( "A body whose part waited for its model is made once it is in, and not again in every step after" )
{
    PhysicsFixture f;
    Scene scene;
    PhysicsFixture::Ground( scene );
    const Entity raft = PhysicsFixture::Place( scene, "raft", Transform{ .mPosition = { 0.0f, 1.0f, 0.0f } } );
    scene.Add<RigidBody>( raft );
    const Entity deck = PhysicsFixture::Place( scene, "deck", Transform{}, raft );
    scene.Add<ConvexCollider>(
        deck, ConvexCollider{ .mModel = f.AddModel( "models/deck.glb", MakeBox( vec3( 1.0f, 0.2f, 1.0f ) ) ) } );
    scene.Add<Script>( raft, Script{ .mAsset = f.AddScript( "scripts/hears.luau", R"(
        type Self = { entity: entity }

        function on_collision( self: Self, other: entity, point: vector, normal: vector )
            record( other.name )
        end
    )" ) } );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 120 );
    CHECK_FALSE( f.TakeRecorded().empty() );
    // At rest it goes on touching what it touched: a body made anew would
    // meet the ground anew.
    f.Steps( world, 60 );
    CHECK( f.TakeRecorded().empty() );
}

TEST_CASE( "A snapshot of a body of parts plays on as the world did" )
{
    PhysicsFixture f;
    const auto level = [] {
        Scene scene;
        PhysicsFixture::Ground( scene );
        const Entity bar = Dumbbell( scene, vec3( 0.0f, 2.0f, 0.0f ) );
        scene.Get<Transform>( bar ).mRotation = vec3( 0.2f, 0.3f, 0.4f );
        PhysicsFixture::Crate( scene, "crate", vec3( 0.5f, 4.0f, 0.0f ) );
        return scene;
    };
    const auto positions = []( World& world ) {
        vector<vec3> at;
        for ( const Entity entity : world.GetScene().EntitiesWith<Transform>() )
            at.push_back( world.GetScene().Get<Transform>( entity ).mPosition );
        return at;
    };
    World world( f.mApp, level() );
    f.Steps( world, 30 );
    const WorldSnapshot snapshot = world.Snapshot();
    f.Steps( world, 60 );
    const vector<vec3> expected = positions( world );
    world.Restore( snapshot );
    f.Steps( world, 60 );
    CHECK( positions( world ) == expected );
}

TEST_CASE( "A scatter's trunks are in the way, where they stand, and gone with it" )
{
    PhysicsFixture f( []( App& app, AssetRegistry& assets ) { app.AddModule( ScatterModule( assets ) ); } );
    Scene scene;
    const Entity ground = PhysicsFixture::Place( scene, "ground", Transform{ .mPosition = { 5.0f, 1.0f, 0.0f } } );
    scene.Add<Model>(
        ground, Model{ .mAsset = f.AddModel( "ground.obj", MakePlane( 20.0f ) ), .mMaterials = {}, .mTint = {} } );
    const Entity wood = PhysicsFixture::Place( scene, "wood", Transform{ .mRotation = { 0.0f, 0.7f, 0.0f } }, ground );
    scene.Add<Scatter>( wood, Scatter{ .mModels = { f.AddModel( "tree.obj", MakeBox( vec3( 1.0f, 6.0f, 1.0f ) ) ) },
                                       .mDensity = 2.0f,
                                       .mTrunk = 0.4f } );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 2 );
    PhysicsWorld& physics = world.Get<PhysicsWorld>();
    const ScatterLayout layout = *world.GetScene().Get<ScatterRuntime>( wood ).mLayout;
    REQUIRE( layout.mTrunks.size() > 3 );
    for ( const auto& [foot, height] : layout.mTrunks )
    {
        const vec3 middle = vec3( foot ) + vec3( 0.0f, height * 0.5f, 0.0f );
        const auto hitMaybe = physics.TryRaycast( middle + vec3( 1.0f, 0.0f, 0.0f ), middle );
        REQUIRE( hitMaybe );
        CHECK( hitMaybe->mEntity == wood );
        CHECK( hitMaybe->mPoint.x == doctest::Approx( middle.x + foot.w ).epsilon( 0.01 ) );
        CHECK_FALSE( physics.TryRaycast( middle + vec3( 1.0f, height, 0.0f ), middle + vec3( 0.0f, height, 0.0f ) ) );
    }
    const vec3 middle = vec3( layout.mTrunks[0].first ) + vec3( 0.0f, 1.0f, 0.0f );
    world.GetScene().Remove<Scatter>( wood );
    f.Steps( world, 2 );
    CHECK_FALSE( physics.TryRaycast( middle + vec3( 1.0f, 0.0f, 0.0f ), middle ) );
}
