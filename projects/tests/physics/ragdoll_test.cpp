// A ragdoll: a skinned model's bones as bodies when it is on - falling from
// the pose they had, drawn as they lie, pushed -, the animator's again when
// it is off, and played on from a snapshot as it did.
#include "bubble/render/render_scene.hpp"
#include "log_watch.hpp"
#include "physics/physics_fixture.hpp"

using namespace bubble;
using namespace bubble::test;

namespace
{
// A figure of sticks, standing, facing +Z where its toe points, its bones
// named as Mixamo names them: hips, a spine, a neck, a head, an arm out to
// the side with a forearm, a hand and a finger too short to be a bone of its
// own, a leg with a knee and a foot.
ModelAsset Figure()
{
    ModelAsset model;
    const auto joint = [&]( string_view name, vec3 at, i32 parent ) {
        const mat4 rest = glm::translate( mat4( 1.0f ), at );
        model.mJoints.push_back( ModelJoint{
            .mName = string( name ), .mRest = rest, .mInverseBind = glm::inverse( rest ), .mParent = parent } );
    };
    joint( "Hips", { 0.0f, 0.9f, 0.0f }, -1 );
    joint( "Spine", { 0.0f, 1.3f, 0.0f }, 0 );
    joint( "Neck", { 0.0f, 1.6f, 0.0f }, 1 );
    joint( "Head", { 0.0f, 1.8f, 0.0f }, 2 );
    joint( "HeadTop_End", { 0.0f, 2.0f, 0.0f }, 3 );
    joint( "LeftArm", { 0.3f, 1.55f, 0.0f }, 1 );
    joint( "LeftForeArm", { 0.6f, 1.55f, 0.0f }, 5 );
    joint( "LeftHand", { 0.85f, 1.55f, 0.0f }, 6 );
    joint( "LeftHandIndex", { 0.88f, 1.55f, 0.0f }, 7 );
    joint( "LeftUpLeg", { 0.12f, 0.85f, 0.0f }, 0 );
    joint( "LeftLeg", { 0.12f, 0.48f, 0.0f }, 9 );
    joint( "LeftFoot", { 0.12f, 0.08f, 0.0f }, 10 );
    joint( "LeftToeBase", { 0.12f, 0.02f, 0.15f }, 11 );
    model.mMin = vec3( -0.3f, 0.0f, -0.3f );
    model.mMax = vec3( 0.8f, 2.0f, 0.3f );
    return model;
}

Entity Figure( PhysicsFixture& f, Scene& scene, bool active )
{
    const AssetId figure = f.AddModel( "models/figure.glb", Figure() );
    const Entity entity = PhysicsFixture::Place( scene, "figure", Transform{} );
    scene.Add<Model>( entity, Model{ .mAsset = figure, .mMaterials = {}, .mTint = {} } );
    scene.Add<Ragdoll>( entity, Ragdoll{ .mActive = active } );
    return entity;
}

// Where a joint is drawn, in the world: the skin's matrix undone, after a
// frame that takes no time - the skin is posed in the frame's phases.
vec3 JointAt( World& world, Entity entity, size_t joint )
{
    world.Frame( 0.0 );
    const SkinPose& skin = world.GetScene().Get<SkinPose>( entity );
    const mat4 pose = skin.mMatrices[joint] * glm::inverse( Figure().mJoints[joint].mInverseBind );
    return vec3( ComputeWorldMatrix( world.GetScene(), entity ) * pose[3] );
}

void SetActive( PhysicsFixture& f, World& world, Entity entity, bool active )
{
    const ComponentTypes& types = f.mApp.GetComponentTypes();
    REQUIRE( types.TrySetField( world.GetScene(), entity, *types.TryFind( "ragdoll"_n ),
                                *FieldPath::TryParse( "active" ), MetaAny( active ) ) );
}
}

TEST_CASE( "A ragdoll off leaves the model be; on, its bones fall to the ground and the model is drawn so" )
{
    PhysicsFixture f;
    Scene scene;
    PhysicsFixture::Ground( scene );
    const Entity figure = Figure( f, scene, false );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 10 );
    CHECK_FALSE( world.GetScene().Has<SkinPose>( figure ) );

    SetActive( f, world, figure, true );
    f.Steps( world, 1 );
    // Where it stood, the moment it comes on.
    CHECK( JointAt( world, figure, 3 ).y == doctest::Approx( 1.8f ).epsilon( 0.02 ) );
    f.Steps( world, 240 );
    // Fallen: the head down by the ground, the finger still on the hand.
    CHECK( JointAt( world, figure, 3 ).y < 0.5f );
    CHECK( glm::distance( JointAt( world, figure, 8 ), JointAt( world, figure, 7 ) ) ==
           doctest::Approx( 0.03f ).epsilon( 0.05 ) );
    // The entity stays where it was; its bones are bodies a ray meets.
    CHECK( PhysicsFixture::PositionOf( world, figure ) == vec3( 0.0f ) );
    const vec3 hips = JointAt( world, figure, 0 );
    const auto hitMaybe =
        world.Get<PhysicsWorld>().TryRaycast( hips + vec3( 0.0f, 3.0f, 0.0f ), hips - vec3( 0.0f, 1.0f, 0.0f ) );
    REQUIRE( hitMaybe );
    CHECK( hitMaybe->mEntity == figure );
}

TEST_CASE( "A ragdoll pushed flies off; turned off, its pose is its animator's again" )
{
    PhysicsFixture f;
    Scene scene;
    const Entity figure = Figure( f, scene, true );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 1 );
    REQUIRE( world.Get<PhysicsWorld>().TryPushRagdoll( figure, vec3( 700.0f, 0.0f, 0.0f ) ) );
    f.Steps( world, 30 );
    CHECK( JointAt( world, figure, 0 ).x > 2.0f );

    SetActive( f, world, figure, false );
    f.Steps( world, 1 );
    CHECK_FALSE( world.GetScene().Has<SkinPose>( figure ) );
    CHECK_FALSE( world.Get<PhysicsWorld>().TryPushRagdoll( figure, vec3( 1.0f ) ) );
}

TEST_CASE( "A ragdoll pushed at a point goes from there: the head first, the feet after; the whole of it no faster" )
{
    PhysicsFixture f;
    const auto pushed = [&f]( opt<vec3> pointMaybe ) {
        Scene scene;
        const Entity figure = Figure( f, scene, true );
        World world( f.mApp, std::move( scene ) );
        f.Steps( world, 1 );
        const f32 head = JointAt( world, figure, 3 ).x;
        const f32 foot = JointAt( world, figure, 11 ).x;
        REQUIRE( world.Get<PhysicsWorld>().TryPushRagdoll( figure, vec3( 90.0f, 0.0f, 0.0f ), pointMaybe ) );
        f.Steps( world, 1 );
        const f32 speed = world.Get<PhysicsWorld>().TryRagdollLies( figure )->mVelocity.x;
        f.Steps( world, 5 );
        return vec3( JointAt( world, figure, 3 ).x - head, JointAt( world, figure, 11 ).x - foot, speed );
    };
    const vec3 whole = pushed( nullopt );
    const vec3 head = pushed( vec3( -0.1f, 1.9f, 0.0f ) );
    const vec3 foot = pushed( vec3( 0.12f, 0.1f, 0.0f ) );
    CHECK( head.x > 2.0f * whole.x );
    CHECK( head.y < 0.5f * whole.y );
    CHECK( foot.y > 2.0f * whole.y );
    CHECK( foot.x < 0.5f * whole.x );
    CHECK( head.z == doctest::Approx( whole.z ).epsilon( 0.15 ) );
    CHECK( foot.z == doctest::Approx( whole.z ).epsilon( 0.15 ) );
}

TEST_CASE( "A stiff ragdoll falls in the pose it had; let down, it folds as a limp one does" )
{
    PhysicsFixture f;
    const ModelAsset model = Figure();
    const ComponentTypes& types = f.mApp.GetComponentTypes();
    const auto stiffen = [&]( World& world, Entity figure, f32 stiffness ) {
        REQUIRE( types.TrySetField( world.GetScene(), figure, *types.TryFind( "ragdoll"_n ),
                                    *FieldPath::TryParse( "stiffness" ), MetaAny( stiffness ) ) );
    };
    // How far its joints are bent from how it stood, all told, degrees: the
    // most they are while it is knocked on its back, with `stiffness` till
    // `lets` steps are gone and none after.
    const auto falls = [&]( f32 stiffness, int lets ) {
        Scene scene;
        PhysicsFixture::Ground( scene );
        const Entity figure = Figure( f, scene, true );
        scene.Get<Ragdoll>( figure ).mStiffness = stiffness;
        World world( f.mApp, std::move( scene ) );
        f.Steps( world, 1 );
        REQUIRE( world.Get<PhysicsWorld>().TryPushRagdoll( figure, vec3( 0.0f, 0.0f, -90.0f ) ) );
        f32 most = 0.0f;
        for ( int step = 0; step < 90; ++step )
        {
            if ( step == lets )
                stiffen( world, figure, 0.0f );
            f.Steps( world, 1 );
            world.Frame( 0.0 );
            const SkinPose& skin = world.GetScene().Get<SkinPose>( figure );
            const auto turn = [&]( size_t j ) {
                return glm::quat_cast( mat3( skin.mMatrices[j] * glm::inverse( model.mJoints[j].mInverseBind ) ) );
            };
            f32 bent = 0.0f;
            for ( const size_t joint : { size_t( 1 ), size_t( 5 ), size_t( 6 ), size_t( 9 ), size_t( 10 ) } )
            {
                const quat from = glm::inverse( turn( static_cast<size_t>( model.mJoints[joint].mParent ) ) );
                bent += glm::degrees( 2.0f * std::acos( std::min( 1.0f, std::abs( ( from * turn( joint ) ).w ) ) ) );
            }
            most = std::max( most, bent );
        }
        CHECK( JointAt( world, figure, 3 ).y < 0.7f );
        return most;
    };
    const f32 limp = falls( 0.0f, -1 );
    const f32 stiff = falls( 1.0f, -1 );
    const f32 let = falls( 1.0f, 20 );
    const f32 between = falls( 0.15f, -1 );
    CHECK( stiff < 0.5f * limp );
    CHECK( between > 1.2f * stiff );
    CHECK( between < 0.9f * limp );
    CHECK( let > 1.3f * stiff );
}

TEST_CASE( "A character falls on the way it went, through its own bones" )
{
    PhysicsFixture f;
    Scene scene;
    PhysicsFixture::Ground( scene );
    const Entity player = PhysicsFixture::Place( scene, "player", Transform{ .mPosition = vec3( 0, 0.01f, 0 ) } );
    scene.Add<CharacterController>( player );
    const Entity figure = CreateChild( scene, player, *Text::TryFrom( "body" ) );
    scene.Add<Transform>( figure );
    scene.Add<Model>( figure,
                      Model{ .mAsset = f.AddModel( "models/figure.glb", Figure() ), .mMaterials = {}, .mTint = {} } );
    scene.Add<Ragdoll>( figure );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 5 );
    PhysicsWorld& physics = world.Get<PhysicsWorld>();
    CHECK_FALSE( physics.TryRagdollLies( figure ) );
    REQUIRE( physics.TrySetCharacterVelocity( player, vec3( 4, 0, 0 ) ) );
    SetActive( f, world, figure, true );
    f.Steps( world, 2 );
    REQUIRE( physics.TryRagdollLies( figure ) );
    CHECK( physics.TryRagdollLies( figure )->mVelocity.x == doctest::Approx( 4.0f ).epsilon( 0.1 ) );
    // Standing in them, it is not pushed about, nor holds them up.
    REQUIRE( physics.TrySetCharacterVelocity( player, vec3( 0 ) ) );
    const vec3 stood = PhysicsFixture::PositionOf( world, player );
    f.Steps( world, 180 );
    CHECK( glm::distance( PhysicsFixture::PositionOf( world, player ), stood ) < 0.02f );
    CHECK( physics.TryRagdollLies( figure )->mPosition.y < 0.5f );
    CHECK( glm::length( physics.TryRagdollLies( figure )->mVelocity ) < 0.5f );
}

TEST_CASE( "A limb goes on with the swing it had as the ragdoll came on, and a hand stays bent as it was" )
{
    PhysicsFixture f;
    const ModelAsset model = Figure();
    constexpr size_t cSpine = 1, cArm = 5, cHand = 7;
    const vec3 up( 0.0f, 0.0f, 1.0f );
    // The skin with the arm raised by `angle` at the shoulder, the hand bent
    // at the wrist.
    const auto posed = [&]( f32 angle ) {
        vector<mat4> poses;
        vector<mat4> skin;
        for ( size_t j = 0; j < model.mJoints.size(); ++j )
        {
            const ModelJoint& joint = model.mJoints[j];
            const auto parent = static_cast<size_t>( std::max( joint.mParent, 0 ) );
            mat4 pose = joint.mParent < 0 ? joint.mRest
                                          : poses[parent] * glm::inverse( model.mJoints[parent].mRest ) * joint.mRest;
            if ( j == cArm )
                pose *= glm::mat4_cast( glm::angleAxis( angle, up ) );
            if ( j == cHand )
                pose *= glm::mat4_cast( glm::angleAxis( 0.7f, vec3( 0.0f, 1.0f, 0.0f ) ) );
            poses.push_back( pose );
            skin.push_back( pose * joint.mInverseBind );
        }
        return skin;
    };
    // How far a joint is turned from another, a tenth of a second after.
    const auto turned = [&]( f32 speed, size_t from, size_t to, vec3 axis ) {
        Scene scene;
        const Entity figure = Figure( f, scene, false );
        scene.Add<SkinPose>(
            figure,
            SkinPose{ .mMatrices = posed( 0.2f ), .mBefore = posed( 0.2f - speed / 60.0f ), .mSpan = 1.0f / 60.0f } );
        World world( f.mApp, std::move( scene ) );
        SetActive( f, world, figure, true );
        f.Steps( world, 6 );
        world.Frame( 0.0 );
        const SkinPose& skin = world.GetScene().Get<SkinPose>( figure );
        const auto turn = [&]( size_t j ) {
            return glm::quat_cast( mat3( skin.mMatrices[j] * glm::inverse( model.mJoints[j].mInverseBind ) ) );
        };
        const quat between = glm::inverse( turn( from ) ) * turn( to );
        return 2.0f * std::atan2( glm::dot( vec3( between.x, between.y, between.z ), axis ), between.w );
    };
    CHECK( turned( 0.0f, cSpine, cArm, up ) == doctest::Approx( 0.2f ).epsilon( 0.1 ) );
    // Four radians a second, some of it gone into the body it hangs on.
    CHECK( turned( 4.0f, cSpine, cArm, up ) > 0.45f );
    CHECK( turned( -4.0f, cSpine, cArm, up ) < -0.05f );
    CHECK( turned( 4.0f, cHand - 1, cHand, vec3( 0.0f, 1.0f, 0.0f ) ) == doctest::Approx( 0.7f ).epsilon( 0.01 ) );
}

TEST_CASE( "A script pushes a ragdoll in the step it switches it on" )
{
    PhysicsFixture f;
    Scene scene;
    const Entity figure = Figure( f, scene, false );
    const AssetId script = f.AddScript( "scripts/fall.luau", R"(
        local P = props {}
        type Self = typeof( P ) & { entity: entity }

        function on_fixed_update( self: Self, dt: number )
            if not self.entity.ragdoll.active then
                self.entity.ragdoll.active = true
                self.entity.ragdoll:push( vector.create( 700, 0, 0 ) )
            end
        end
    )" );
    scene.Add<Script>( figure, Script{ .mAsset = script } );
    LogWatch log;
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 32 );
    CHECK( JointAt( world, figure, 0 ).x > 2.0f );
    for ( const LogEntry& entry : log.Entries() )
        CHECK_MESSAGE( entry.mLevel != LogLevel::Error, entry.mText );
}

TEST_CASE( "A ragdoll let go stands its entity up where the pelvis lies: on the ground, turned as the body, no lean" )
{
    PhysicsFixture f;
    Scene scene;
    PhysicsFixture::Ground( scene );
    const Entity figure = Figure( f, scene, true );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 1 );
    // Off to the side, turning about the up as it goes.
    REQUIRE( world.Get<PhysicsWorld>().TryPushRagdoll( figure, vec3( 250.0f, 0.0f, 120.0f ) ) );
    f.Steps( world, 240 );
    const vec3 pelvis = JointAt( world, figure, 0 );
    REQUIRE( glm::length( vec3( pelvis.x, 0.0f, pelvis.z ) ) > 0.5f );

    SetActive( f, world, figure, false );
    f.Steps( world, 1 );
    const Transform& transform = world.GetScene().Get<Transform>( figure );
    CHECK( transform.mPosition.x == doctest::Approx( pelvis.x ).epsilon( 0.01 ) );
    CHECK( transform.mPosition.z == doctest::Approx( pelvis.z ).epsilon( 0.01 ) );
    CHECK( transform.mPosition.y == doctest::Approx( 0.0f ).scale( 1.0 ).epsilon( 0.01 ) );
    CHECK( transform.mRotation.x == doctest::Approx( 0.0f ).scale( 1.0 ).epsilon( 0.001 ) );
    CHECK( transform.mRotation.z == doctest::Approx( 0.0f ).scale( 1.0 ).epsilon( 0.001 ) );
    // Its animator's pose again, standing there.
    CHECK_FALSE( world.GetScene().Has<SkinPose>( figure ) );
}

TEST_CASE( "A ragdoll with no skinned model says why" )
{
    PhysicsFixture f;
    Scene scene;
    const Entity loose = PhysicsFixture::Place( scene, "loose", Transform{} );
    scene.Add<Ragdoll>( loose, Ragdoll{ .mActive = true } );
    const LogWatch log;
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 1 );
    CHECK( log.Saw( LogLevel::Error, { "/loose: ragdoll: no model - it goes on a skinned model" } ) );
}

TEST_CASE( "A snapshot of a ragdoll falling plays on as the world did" )
{
    PhysicsFixture f;
    World world( f.mApp, [&] {
        Scene scene;
        PhysicsFixture::Ground( scene );
        scene.Get<Ragdoll>( Figure( f, scene, true ) ).mStiffness = 0.3f;
        PhysicsFixture::Crate( scene, "crate", vec3( 0.2f, 3.0f, 0.0f ) );
        return scene;
    }() );
    const Entity figure = *TryResolve( world.GetScene(), EntityPath{ *Text::TryFrom( "/figure" ) } );
    const auto joints = [&]( World& in ) {
        vector<vec3> at;
        for ( size_t joint = 0; joint < Figure().mJoints.size(); ++joint )
            at.push_back( JointAt( in, figure, joint ) );
        return at;
    };
    f.Steps( world, 20 );
    const WorldSnapshot snapshot = world.Snapshot();
    f.Steps( world, 60 );
    const vector<vec3> expected = joints( world );
    world.Restore( snapshot );
    f.Steps( world, 60 );
    CHECK( joints( world ) == expected );
}

TEST_CASE( "A ragdoll's joints keep a human's limits: a knee bends back, an elbow forward, the head turns only so far" )
{
    PhysicsFixture f;
    Scene scene;
    PhysicsFixture::Ground( scene );
    const Entity wall = PhysicsFixture::Place( scene, "wall", Transform{ .mPosition = { 1.5f, 1.0f, 0.0f } } );
    scene.Add<BoxCollider>( wall, BoxCollider{ .mSize = { 0.4f, 2.0f, 4.0f } } );
    const Entity figure = Figure( f, scene, true );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 1 );
    const ModelAsset model = Figure();
    // A joint's turn from its parent's, from how it stood as the ragdoll came on.
    const auto relative = [&]( size_t joint ) {
        world.Frame( 0.0 );
        const SkinPose& skin = world.GetScene().Get<SkinPose>( figure );
        const auto pose = [&]( size_t j ) {
            return glm::quat_cast( mat3( skin.mMatrices[j] * glm::inverse( model.mJoints[j].mInverseBind ) ) );
        };
        return glm::inverse( pose( static_cast<size_t>( model.mJoints[joint].mParent ) ) ) * pose( joint );
    };
    // Its whole turn, and its turn about `axis`, degrees.
    const auto whole = []( const quat& q ) {
        return glm::degrees( 2.0f * std::acos( std::min( 1.0f, std::abs( q.w ) ) ) );
    };
    const auto about = []( quat q, vec3 axis ) {
        if ( q.w < 0.0f )
            q = -q;
        return glm::degrees( 2.0f * std::atan2( glm::dot( vec3( q.x, q.y, q.z ), axis ), q.w ) );
    };
    constexpr size_t cNeck = 2, cHead = 3, cForeArm = 6, cLeg = 10;
    const quat neck = relative( cNeck ), head = relative( cHead ), elbow = relative( cForeArm ),
               knee = relative( cLeg );
    f32 neckMost = 0, headMost = 0, chestMost = 0;
    f32 kneeLeast = 0, kneeMost = 0, elbowLeast = 0, elbowMost = 0;
    // Shoved into the wall at a run.
    REQUIRE( world.Get<PhysicsWorld>().TryPushRagdoll( figure, vec3( 300.0f, 60.0f, 40.0f ) ) );
    for ( int frame = 0; frame < 240; ++frame )
    {
        f.Steps( world, 1 );
        neckMost = std::max( neckMost, whole( glm::inverse( neck ) * relative( cNeck ) ) );
        headMost = std::max( headMost, whole( glm::inverse( head ) * relative( cHead ) ) );
        // The head from the chest: the neck's turn and its own.
        chestMost =
            std::max( chestMost, whole( glm::inverse( neck * head ) * ( relative( cNeck ) * relative( cHead ) ) ) );
        // The knee's hinge is X - back from the toe's +Z -, the elbow's -Y -
        // forward from the arm out along +X.
        const f32 kneeBent = about( glm::inverse( knee ) * relative( cLeg ), vec3( 1.0f, 0.0f, 0.0f ) );
        const f32 elbowBent = about( glm::inverse( elbow ) * relative( cForeArm ), vec3( 0.0f, -1.0f, 0.0f ) );
        kneeLeast = std::min( kneeLeast, kneeBent );
        kneeMost = std::max( kneeMost, kneeBent );
        elbowLeast = std::min( elbowLeast, elbowBent );
        elbowMost = std::max( elbowMost, elbowBent );
    }
    // Swing and twist together, and the give of a hard landing.
    CHECK( neckMost < 30.0f );
    CHECK( headMost < 35.0f );
    // Never both at their most at once: under the 65 of the two together.
    CHECK( chestMost < 60.0f );
    // Bent, and only the one way: never past straight by more than a little.
    CHECK( kneeMost > 20.0f );
    CHECK( kneeLeast > -10.0f );
    CHECK( elbowMost > 20.0f );
    CHECK( elbowLeast > -10.0f );
}

TEST_CASE( "Between the steps a ragdoll's bones are drawn on their way" )
{
    PhysicsFixture f;
    Scene scene;
    const Entity figure = Figure( f, scene, true );
    World world( f.mApp, std::move( scene ) );
    f.Steps( world, 60 );
    const auto hips = [&] {
        const SkinPose& skin = world.GetScene().Get<SkinPose>( figure );
        return ( skin.mMatrices[0] * glm::inverse( Figure().mJoints[0].mInverseBind ) )[3].y;
    };
    // Falling some ten metres a second, four frames a step.
    world.Frame( 1.0 / 60 );
    f32 before = hips();
    for ( int frame = 0; frame < 12; ++frame )
    {
        world.Frame( 1.0 / 240 );
        const f32 now = hips();
        CHECK( before - now == doctest::Approx( 10.0f / 240 ).epsilon( 0.25 ) );
        before = now;
    }
}
