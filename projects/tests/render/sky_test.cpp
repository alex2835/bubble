// The sky: seen behind a scene, reflected by its metals and lighting its
// surfaces. Not on the web, as gpu_test.cpp.
#ifndef __EMSCRIPTEN__
#include "render/render_fixture.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr i32 cSize = 64;
constexpr Color cRed{ .mR = 1.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f };
constexpr Color cGreen{ .mR = 0.0f, .mG = 1.0f, .mB = 0.0f, .mA = 1.0f };
constexpr Color cBlue{ .mR = 0.0f, .mG = 0.0f, .mB = 1.0f, .mA = 1.0f };

// Red overhead, green at the horizon, blue below.
Sky Flag()
{
    return Sky{ .mZenith = cRed, .mHorizon = cGreen, .mGround = cBlue };
}

Entity AddEye( Scene& scene, vec3 position, f32 pitch )
{
    const Entity eye = CreateChild( scene, scene.Root(), Make( "eye" ) );
    scene.Add<Transform>( eye, Transform{ .mPosition = position, .mRotation = { pitch, 0.0f, 0.0f } } );
    scene.Add<Camera>( eye );
    return eye;
}

Entity AddSky( Scene& scene, const Sky& sky )
{
    const Entity entity = CreateChild( scene, scene.Root(), Make( "sky" ) );
    scene.Add<Sky>( entity, sky );
    return entity;
}

// A ball before the eye, of the material `json` says.
Entity AddBall( RenderFixture& f, Scene& scene, const string& json )
{
    const Entity ball = CreateChild( scene, scene.Root(), Make( "ball" ) );
    scene.Add<Transform>( ball );
    scene.Add<Model>( ball, Model{ .mAsset = f.ImportModel( "models/ball.glb", MakeSphere( 1.0f, 48 ) ),
                                   .mMaterials = { f.ImportMaterial( "materials/ball.mat", json ) },
                                   .mTint = {} } );
    return ball;
}

bool Reddest( vec3 color )
{
    return color.r > color.g and color.r > color.b;
}
bool Greenest( vec3 color )
{
    return color.g > color.r and color.g > color.b;
}
bool Bluest( vec3 color )
{
    return color.b > color.r and color.b > color.g;
}
}

TEST_CASE( "The sky goes from its horizon up to its zenith and down into its ground, wherever the camera is" )
{
    RenderFixture f( cSize );
    f.mView.SetBackground( nullopt );
    for ( const vec3 position : { vec3( 0.0f ), vec3( 9000.0f, 400.0f, -7000.0f ) } )
    {
        const auto middle = [&]( f32 pitch ) {
            Scene scene;
            AddSky( scene, Flag() );
            AddEye( scene, position, pitch );
            World world( f.mApp, std::move( scene ) );
            return ColorAt( f.Draw( world, 2 ), cSize, cSize / 2, cSize / 2 );
        };
        CHECK( Reddest( middle( glm::radians( 80.0f ) ) ) );
        CHECK( Greenest( middle( 0.0f ) ) );
        CHECK( Bluest( middle( glm::radians( -80.0f ) ) ) );
    }
}

TEST_CASE( "A polished metal shows the sky it faces, a rough surface is lit by its half of it" )
{
    for ( const string json : { R"({ "params": { "metallic": 1, "roughness": 0.05 } })",
                                R"({ "params": { "metallic": 0, "roughness": 1 } })" } )
    {
        CAPTURE( json );
        RenderFixture f( cSize );
        f.mView.SetBackground( nullopt );
        Scene scene;
        AddSky( scene, Flag() );
        AddEye( scene, vec3( 0.0f, 0.0f, 3.0f ), 0.0f );
        AddBall( f, scene, json );
        World world( f.mApp, std::move( scene ) );
        const vector<u8> pixels = f.Draw( world );
        // The ball fills most of the picture; its top faces up, but not
        // so far round that it mirrors what is behind it.
        CHECK( Reddest( ColorAt( pixels, cSize, cSize / 2, cSize / 2 - 16 ) ) );
        CHECK( Bluest( ColorAt( pixels, cSize, cSize / 2, cSize / 2 + 16 ) ) );
    }
}

TEST_CASE( "A sky changed while the world runs lights it anew, and light 0 lights nothing" )
{
    RenderFixture f( cSize );
    f.mView.SetBackground( nullopt );
    Scene scene;
    const Entity sky = AddSky( scene, Sky{ .mZenith = cRed, .mHorizon = cRed, .mGround = cRed } );
    AddEye( scene, vec3( 0.0f, 0.0f, 3.0f ), 0.0f );
    AddBall( f, scene, R"({ "params": { "roughness": 1 } })" );
    World world( f.mApp, std::move( scene ) );
    const auto ball = [&] { return ColorAt( f.Draw( world ), cSize, cSize / 2, cSize / 2 ); };
    CHECK( Reddest( ball() ) );

    world.GetScene().Get<Sky>( sky ) = Sky{ .mZenith = cBlue, .mHorizon = cBlue, .mGround = cBlue };
    CHECK( Bluest( ball() ) );

    world.GetScene().Get<Sky>( sky ).mLight = 0.0f;
    const vector<u8> pixels = f.Draw( world );
    CHECK( ColorAt( pixels, cSize, cSize / 2, cSize / 2 ) == vec3( 0.0f ) );
    // The sky itself is as bright as it was.
    CHECK( Bluest( ColorAt( pixels, cSize, 1, 1 ) ) );
}

TEST_CASE( "The first directional light is the sun in the sky, none with sun_size 0" )
{
    RenderFixture f( cSize );
    f.mView.SetBackground( nullopt );
    const auto middle = [&]( f32 sunSize, f32 turn ) {
        Scene scene;
        AddSky( scene,
                Sky{ .mZenith = cBlue, .mHorizon = cBlue, .mGround = cBlue, .mIntensity = 0.2f, .mSunSize = sunSize } );
        // The sun shines from where the eye looks.
        const Entity sun = CreateChild( scene, scene.Root(), Make( "sun" ) );
        scene.Add<Transform>( sun, Transform{ .mRotation = { glm::radians( -30.0f ), turn, 0.0f } } );
        scene.Add<DirectionalLight>( sun );
        AddEye( scene, vec3( 0.0f ), glm::radians( 30.0f ) );
        World world( f.mApp, std::move( scene ) );
        return ColorAt( f.Draw( world, 2 ), cSize, cSize / 2, cSize / 2 );
    };
    const f32 behind = glm::radians( 180.0f );
    CHECK( middle( 0.1f, behind ).r > 0.9f );
    CHECK( Bluest( middle( 0.1f, 0.0f ) ) );
    CHECK( Bluest( middle( 0.0f, behind ) ) );
}
#endif
