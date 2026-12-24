// Grass: blades the GPU makes of nothing, on whatever model they are given
// to. Not on the web, as gpu_test.cpp.
#ifndef __EMSCRIPTEN__
#include "render/render_fixture.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr i32 cSize = 96;
constexpr vec3 cDown( -1.5707963f, 0.0f, 0.0f );

// A red ground - what is green is grass -, the eye 6 meters over its middle
// looking straight down: X is right, -Z up the picture.
struct Meadow : RenderFixture
{
    Scene mScene;
    Entity mGround;
    Entity mEye;

    explicit Meadow( const ModelAsset& ground = MakePlane( 20.0f ), vec3 position = vec3( 0.0f ) )
        : RenderFixture( cSize )
    {
        const Color white{ .mR = 1.0f, .mG = 1.0f, .mB = 1.0f, .mA = 1.0f };
        mScene.Add<Sky>( Child( "sky" ), Sky{ .mZenith = white, .mHorizon = white, .mGround = white } );
        mEye = Child( "eye" );
        mScene.Add<Transform>( mEye, Transform{ .mPosition = { 0.0f, 6.0f, 0.0f }, .mRotation = cDown } );
        mScene.Add<Camera>( mEye );
        mGround = AddModel( "ground", ground, position );
    }

    Entity Child( string_view name ) { return CreateChild( mScene, mScene.Root(), Make( name ) ); }

    Entity AddModel( string_view name, const ModelAsset& model, vec3 position )
    {
        const AssetId red = ImportMaterial(
            "materials/red.mat", R"({ "params": { "base_color": [ 0.6, 0.05, 0.05, 1 ], "roughness": 1 } })" );
        const Entity entity = Child( name );
        mScene.Add<Transform>( entity, Transform{ .mPosition = position } );
        mScene.Add<Model>( entity, Model{ .mAsset = ImportModel( format( "models/{}.glb", name ), model ),
                                          .mMaterials = { red },
                                          .mTint = {} } );
        return entity;
    }

    static Grass Thick()
    {
        return Grass{ .mDensity = 400.0f,
                      .mHeight = 0.4f,
                      .mWidth = 0.05f,
                      .mColor = { .mR = 0.2f, .mG = 0.9f, .mB = 0.2f, .mA = 1.0f },
                      .mRootColor = { .mR = 0.1f, .mG = 0.6f, .mB = 0.1f, .mA = 1.0f } };
    }
};

// How much of a part of the picture - shares of it - is grass.
f32 GreenOf( const vector<u8>& pixels, vec2 from = vec2( 0.0f ), vec2 to = vec2( 1.0f ) )
{
    i32 green = 0;
    i32 all = 0;
    for ( i32 y = static_cast<i32>( from.y * cSize ); y < static_cast<i32>( to.y * cSize ); ++y )
        for ( i32 x = static_cast<i32>( from.x * cSize ); x < static_cast<i32>( to.x * cSize ); ++x )
        {
            const vec3 color = ColorAt( pixels, cSize, x, y );
            green += color.g > color.r and color.g > color.b * 1.2f ? 1 : 0;
            ++all;
        }
    return static_cast<f32>( green ) / static_cast<f32>( all );
}

f32 Unlike( const vector<u8>& a, const vector<u8>& b )
{
    REQUIRE( a.size() == b.size() );
    f32 sum = 0;
    for ( size_t at = 0; at < a.size(); ++at )
        sum += abs( static_cast<f32>( a[at] ) - static_cast<f32>( b[at] ) );
    return sum / static_cast<f32>( a.size() );
}
}

TEST_CASE( "Grass covers its entity's model, and goes with the component" )
{
    Meadow f;
    World world( f.mApp, std::move( f.mScene ) );
    CHECK( GreenOf( f.Draw( world ) ) == 0.0f );
    CHECK( f.mView.Stats().mGrassBlades == 0 );

    Scene& scene = world.GetScene();
    scene.Add<Grass>( f.mGround, Meadow::Thick() );
    CHECK( GreenOf( f.Draw( world ) ) > 0.8f );
    CHECK( f.mView.Stats().mGrassBlades > 0 );
    // Thinner is less of it, and none is none.
    scene.Get<Grass>( f.mGround ).mDensity = 20.0f;
    const f32 thin = GreenOf( f.Draw( world ) );
    CHECK( thin > 0.01f );
    CHECK( thin < 0.6f );
    scene.Get<Grass>( f.mGround ).mDensity = 0.0f;
    CHECK( GreenOf( f.Draw( world ) ) == 0.0f );

    scene.Get<Grass>( f.mGround ).mDensity = 400.0f;
    scene.Remove<Grass>( f.mGround );
    CHECK( GreenOf( f.Draw( world ) ) == 0.0f );
}

TEST_CASE( "Grass ends where its model does, stands at its height, and follows it when it is moved" )
{
    // Three meters square and one high, its top at 1.5.
    Meadow f( MakeBox( vec3( 3.0f, 1.0f, 3.0f ) ), vec3( -1.5f, 1.0f, 0.0f ) );
    f.AddModel( "floor", MakePlane( 20.0f ), vec3( 0.0f ) );
    f.mScene.Add<Grass>( f.mGround, Meadow::Thick() );
    World world( f.mApp, std::move( f.mScene ) );
    const vector<u8> pixels = f.Draw( world );
    CHECK( GreenOf( pixels, vec2( 0.15f, 0.35f ), vec2( 0.4f, 0.65f ) ) > 0.8f );
    CHECK( GreenOf( pixels, vec2( 0.65f, 0.0f ), vec2( 1.0f ) ) == 0.0f );

    Scene& scene = world.GetScene();
    scene.Get<Transform>( f.mGround ).mPosition.x = 1.5f;
    const vector<u8> moved = f.Draw( world );
    CHECK( GreenOf( moved, vec2( 0.6f, 0.35f ), vec2( 0.85f, 0.65f ) ) > 0.8f );
    CHECK( GreenOf( moved, vec2( 0.0f ), vec2( 0.35f, 1.0f ) ) == 0.0f );

    // Looked at from the side, it stands on the top, not on the floor.
    scene.Get<Transform>( f.mEye ) = Transform{ .mPosition = { 1.5f, 1.5f, 6.0f } };
    const vector<u8> side = f.Draw( world );
    CHECK( GreenOf( side, vec2( 0.4f, 0.45f ), vec2( 0.6f, 0.5f ) ) > 0.5f );
    CHECK( GreenOf( side, vec2( 0.0f, 0.55f ), vec2( 1.0f ) ) < 0.02f );
}

TEST_CASE( "Grass keeps off ground steeper than its max_slope, and past its distance" )
{
    Meadow f;
    f.mScene.Add<Grass>( f.mGround, Meadow::Thick() );
    f.mScene.Get<Transform>( f.mGround ).mRotation.x = glm::radians( 40.0f );
    World world( f.mApp, std::move( f.mScene ) );
    Scene& scene = world.GetScene();
    CHECK( GreenOf( f.Draw( world ), vec2( 0.4f ), vec2( 0.6f ) ) > 0.5f );
    scene.Get<Grass>( f.mGround ).mMaxSlope = glm::radians( 30.0f );
    CHECK( GreenOf( f.Draw( world ) ) == 0.0f );

    scene.Get<Transform>( f.mGround ).mRotation.x = 0.0f;
    CHECK( GreenOf( f.Draw( world ) ) > 0.8f );
    scene.Get<Grass>( f.mGround ).mDistance = 5.0f;
    CHECK( GreenOf( f.Draw( world ) ) == 0.0f );
    CHECK( f.mView.Stats().mGrassBlades == 0 );
}

TEST_CASE( "The wind moves the grass, and without it nothing stirs" )
{
    Meadow f;
    f.mScene.Add<Grass>( f.mGround, Meadow::Thick() );
    const Entity wind = f.Child( "wind" );
    f.mScene.Add<Transform>( wind );
    World world( f.mApp, std::move( f.mScene ) );
    const vector<u8> still = f.Draw( world );
    CHECK( Unlike( still, f.Draw( world, 30 ) ) == 0.0f );

    Scene& scene = world.GetScene();
    scene.Add<Wind>( wind, Wind{ .mStrength = 1.0f } );
    const vector<u8> blown = f.Draw( world );
    CHECK( Unlike( still, blown ) > 1.0f );
    CHECK( Unlike( blown, f.Draw( world, 30 ) ) > 1.0f );
}

TEST_CASE( "The wind blows down its entity's -Z over the ground, its gusts carried on from where they were" )
{
    Meadow f;
    const Entity wind = f.Child( "wind" );
    // Turned to -X, and looking half down.
    f.mScene.Add<Transform>( wind, Transform{ .mRotation = { -0.8f, glm::radians( 90.0f ), 0.0f } } );
    f.mScene.Add<Wind>( wind, Wind{ .mSpeed = 6.0f } );
    World world( f.mApp, std::move( f.mScene ) );
    for ( i32 frame = 0; frame < 60; ++frame )
        world.Frame( 1.0 / 60.0 );
    const opt<RenderWind>& windMaybe = world.Get<RenderScene>().mWindMaybe;
    REQUIRE( windMaybe );
    CHECK( glm::length( windMaybe->mWay - vec2( -1.0f, 0.0f ) ) < 1e-4f );
    CHECK( glm::length( windMaybe->mTravel - vec2( -6.0f, 0.0f ) ) < 1e-2f );

    // Faster from now on, not as if it always had been.
    world.GetScene().Get<Wind>( wind ).mSpeed = 12.0f;
    world.Frame( 1.0 / 60.0 );
    CHECK( glm::length( windMaybe->mTravel - vec2( -6.2f, 0.0f ) ) < 1e-2f );

    // Straight down it blows nowhere.
    world.GetScene().Get<Transform>( wind ).mRotation = cDown;
    world.Frame( 1.0 / 60.0 );
    CHECK_FALSE( windMaybe );
}
#endif
