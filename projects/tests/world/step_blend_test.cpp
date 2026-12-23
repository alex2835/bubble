// Frames between fixed steps: what a step moved is shown on its way through
// it, read there by the frame's own code, and is back where the step left it
// once the frame is over.
#include "bubble/scene/hierarchy.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
// Moves its entity in each step, and says what a frame's code sees of it.
struct Fixture
{
    App mApp{ AppOptions{ .mThreads = 1 } };
    function<void( Scene& )> mOnStep;
    function<void( World& )> mOnFrame;
    Entity mEntity;
    Scope<World> mWorld;

    Fixture()
    {
        mApp.AddModule( TransformModule() );
        mApp.AddModule( ModuleType{ .mName = "mover",
                                    .mDescribe = []( Reflection&, ComponentTypes& ) {},
                                    .mCreate = [this]( World& world ) -> Scope<Module> {
                                        world.AddStep( Phase::Physics,
                                                       [this, &world]( f32 ) { mOnStep( world.GetScene() ); } );
                                        world.AddStep( Phase::Render, [this, &world]( f32 ) { mOnFrame( world ); } );
                                        return CreateScope<Module>();
                                    } } );
        Scene scene;
        mEntity = scene.Create();
        AddToTree( scene, mEntity, scene.Root(), *Text::TryFrom( "box" ) );
        scene.Add<Transform>( mEntity );
        mOnStep = [this]( Scene& s ) { s.Get<Transform>( mEntity ).mPosition.x += 1.0f; };
        mOnFrame = []( World& ) {};
        mWorld = CreateScope<World>( mApp, std::move( scene ), WorldOptions{ .mStepsPerSecond = 10 } );
    }

    Transform& At() { return mWorld->GetScene().Get<Transform>( mEntity ); }
};
}

TEST_CASE( "A frame shows what the last step moved part of the way, and leaves it where the step did" )
{
    Fixture f;
    f32 shown = -1, drawn = -1;
    f.mOnFrame = [&]( World& world ) {
        shown = f.At().mPosition.x;
        drawn = world.GetScene().Get<WorldTransform>( f.mEntity ).mMatrix[3].x;
    };
    // Two steps and a quarter: from 1 to 2, a quarter in.
    f.mWorld->Frame( 0.225 );
    CHECK( shown == doctest::Approx( 1.25f ) );
    CHECK( drawn == doctest::Approx( 1.25f ) );
    CHECK( f.At().mPosition.x == 2.0f );
    // No step due: further on the same way.
    f.mWorld->Frame( 0.05 );
    CHECK( shown == doctest::Approx( 1.75f ) );
    CHECK( f.At().mPosition.x == 2.0f );
}

TEST_CASE( "What the frame's code sets stays set, the rest goes back to the step's" )
{
    Fixture f;
    f.mOnStep = [&]( Scene& ) {
        f.At().mPosition.x += 1.0f;
        f.At().mRotation.y += 0.2f;
    };
    f.mOnFrame = [&]( World& ) { f.At().mPosition = vec3( 9.0f ); };
    f.mWorld->Frame( 0.15 );
    CHECK( f.At().mPosition == vec3( 9.0f ) );
    CHECK( f.At().mRotation.y == 0.2f );
    // Set since the step, it is shown where it was set, not on its way.
    f32 shown = -1;
    f.mOnFrame = [&]( World& ) { shown = f.At().mPosition.x; };
    f.mWorld->Frame( 0.01 );
    CHECK( shown == 9.0f );
}

TEST_CASE( "What a step put far away is shown there, as is a step made by hand" )
{
    Fixture f;
    f32 shown = -1;
    f.mOnFrame = [&]( World& ) { shown = f.At().mPosition.x; };
    f.mOnStep = [&]( Scene& ) { f.At().mPosition.x = 100.0f; };
    f.mWorld->Frame( 0.15 );
    CHECK( shown == 100.0f );

    f.mOnStep = [&]( Scene& ) { f.At().mPosition.x += 1.0f; };
    f.mWorld->SetPaused( true );
    f.mWorld->Step();
    f.mWorld->Frame( 0.03 );
    CHECK( shown == 101.0f );
}

TEST_CASE( "In the middle of a frame a module works from where the steps have things, the frame going on as shown" )
{
    Fixture f;
    f32 inside = -1, after = -1;
    f.mOnFrame = [&]( World& world ) {
        world.AtStep( [&] { inside = f.At().mPosition.x; } );
        after = f.At().mPosition.x;
    };
    f.mWorld->Frame( 0.15 );
    CHECK( inside == 1.0f );
    CHECK( after == doctest::Approx( 0.5f ) );
}

TEST_CASE( "A world restored from a snapshot shows its frames as the one it was taken from" )
{
    Fixture f;
    vector<f32> shown;
    f.mOnFrame = [&]( World& ) { shown.push_back( f.At().mPosition.x ); };
    f.mWorld->Frame( 0.12 );
    const WorldSnapshot snapshot = f.mWorld->Snapshot();
    shown.clear();
    f.mWorld->Frame( 0.03 );
    f.mWorld->Frame( 0.07 );
    const vector<f32> first = std::exchange( shown, {} );
    f.mWorld->Restore( snapshot );
    f.mWorld->Frame( 0.03 );
    f.mWorld->Frame( 0.07 );
    CHECK( shown == first );
}
