// The sky as air the sun shines through, and fog that takes its color and
// glows towards the sun. Not on the web, as gpu_test.cpp.
#ifndef __EMSCRIPTEN__
#include "bubble/render/atmosphere.hpp"
#include "bubble/types/algorithm.hpp"
#include "render/render_fixture.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr i32 cSize = 64;

// How warm a color is: red over blue.
f32 Warmth( vec3 color )
{
    return color.r / max( color.b, 1e-3f );
}

f32 Brightness( vec3 color )
{
    return ( color.r + color.g + color.b ) / 3.0f;
}

// An eye at the origin and the sun `height` degrees up, before the eye: it
// stands at -Z.
struct Day
{
    RenderFixture mDrawing{ cSize };
    Scene mScene;
    Entity mEye;
    Entity mSun;

    explicit Day( f32 height )
    {
        mDrawing.mView.SetBackground( nullopt );
        mEye = CreateChild( mScene, mScene.Root(), Make( "eye" ) );
        mScene.Add<Transform>( mEye );
        mScene.Add<Camera>( mEye );
        mSun = CreateChild( mScene, mScene.Root(), Make( "sun" ) );
        // It shines from where it stands, half a turn from the way there.
        mScene.Add<Transform>( mSun,
                               Transform{ .mRotation = { glm::radians( -height ), glm::radians( 180.0f ), 0.0f } } );
        mScene.Add<DirectionalLight>( mSun, DirectionalLight{ .mColor = Color(), .mIntensity = 5.0f } );
        const Entity sky = CreateChild( mScene, mScene.Root(), Make( "sky" ) );
        mScene.Add<Sky>( sky, Sky{ .mSunSize = 0.0f, .mAtmosphere = true } );
    }

    // The middle of the picture, looking `pitch` degrees up and `yaw` away
    // from the sun.
    vec3 Seen( World& world, f32 pitch, f32 yaw )
    {
        world.GetScene().Get<Transform>( mEye ).mRotation = vec3( glm::radians( pitch ), glm::radians( yaw ), 0.0f );
        return ColorAt( mDrawing.Draw( world, 2 ), cSize, cSize / 2, cSize / 2 );
    }
};
}

TEST_CASE( "The sun's light reddens on its way down and is gone below the horizon" )
{
    const vec3 overhead = SunThroughAir( 1.0f, 1.0f );
    CHECK( overhead.r == doctest::Approx( 1.0f ).epsilon( 0.001 ) );
    CHECK( overhead.b == doctest::Approx( 1.0f ).epsilon( 0.001 ) );
    f32 warmth = Warmth( overhead );
    f32 brightness = Brightness( overhead );
    for ( const f32 height : { 45.0f, 20.0f, 8.0f, 2.0f } )
    {
        CAPTURE( height );
        const vec3 light = SunThroughAir( sin( glm::radians( height ) ), 1.0f );
        CHECK( Warmth( light ) > warmth );
        CHECK( Brightness( light ) < brightness );
        warmth = Warmth( light );
        brightness = Brightness( light );
    }
    CHECK( SunThroughAir( -0.1f, 1.0f ) == vec3( 0.0f ) );
    // Dust takes more of it the lower it is.
    CHECK( Brightness( SunThroughAir( 0.1f, 5.0f ) ) < Brightness( SunThroughAir( 0.1f, 1.0f ) ) );
}

TEST_CASE( "A sky with an atmosphere is blue by day, warm towards a low sun and its night's color after" )
{
    {
        Day day( 60.0f );
        World world( day.mDrawing.mApp, std::move( day.mScene ) );
        const vec3 overhead = day.Seen( world, 80.0f, 180.0f );
        CHECK( overhead.b > overhead.g );
        CHECK( overhead.g > overhead.r );
        // The horizon is paler and brighter than overhead.
        const vec3 horizon = day.Seen( world, 3.0f, 180.0f );
        CHECK( Warmth( horizon ) > Warmth( overhead ) );
        CHECK( Brightness( horizon ) > Brightness( overhead ) );
    }
    {
        Day evening( 2.0f );
        World world( evening.mDrawing.mApp, std::move( evening.mScene ) );
        const vec3 toSun = evening.Seen( world, 3.0f, 0.0f );
        CHECK( toSun.r > toSun.b );
        CHECK( Warmth( toSun ) > Warmth( evening.Seen( world, 80.0f, 0.0f ) ) * 1.5f );
        CHECK( Brightness( toSun ) > Brightness( evening.Seen( world, 3.0f, 180.0f ) ) * 1.3f );
    }
    {
        Day night( -30.0f );
        World world( night.mDrawing.mApp, std::move( night.mScene ) );
        const vec3 overhead = night.Seen( world, 60.0f, 0.0f );
        CHECK( Brightness( overhead ) < 0.12f );
        CHECK( overhead.b > overhead.r );
    }
}

TEST_CASE( "Under an atmosphere what the sun lights goes with its height, and the sun turning is a day going by" )
{
    Day day( 60.0f );
    const Entity eye = day.mEye;
    const Entity sun = day.mSun;
    const Entity floor = CreateChild( day.mScene, day.mScene.Root(), Make( "floor" ) );
    day.mScene.Add<Transform>( floor, Transform{ .mPosition = { 0.0f, -2.0f, 0.0f } } );
    day.mScene.Add<Model>( floor, Model{ .mAsset = day.mDrawing.ImportModel( "models/floor.glb", MakePlane( 100.0f ) ),
                                         .mMaterials = { day.mDrawing.ImportMaterial(
                                             "materials/floor.mat", R"({ "params": { "roughness": 1 } })" ) },
                                         .mTint = {} } );
    day.mScene.Get<Transform>( eye ).mRotation.x = glm::radians( -60.0f );
    World world( day.mDrawing.mApp, std::move( day.mScene ) );
    const auto lit = [&]( f32 height ) {
        world.GetScene().Get<Transform>( sun ).mRotation.x = glm::radians( -height );
        return ColorAt( day.mDrawing.Draw( world ), cSize, cSize / 2, cSize / 2 );
    };
    const vec3 noon = lit( 60.0f );
    const vec3 evening = lit( 6.0f );
    const vec3 night = lit( -20.0f );
    CHECK( Brightness( noon ) > 0.4f );
    CHECK( Warmth( evening ) > Warmth( noon ) );
    CHECK( Brightness( evening ) < Brightness( noon ) );
    CHECK( Brightness( night ) < 0.15f );
    // And back, as it was.
    CHECK( glm::length( lit( 60.0f ) - noon ) < 0.02f );
}

TEST_CASE( "Fog takes the sky's color behind it and glows towards the sun" )
{
    const Color black{ .mR = 0.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f };
    const auto day = [&]( Fog fog ) {
        auto made = CreateScope<Day>( 25.0f );
        const Entity entity = CreateChild( made->mScene, made->mScene.Root(), Make( "fog" ) );
        fog.mColor = black;
        fog.mFalloff = 0.0f;
        made->mScene.Add<Fog>( entity, fog );
        return made;
    };
    const vec3 clear = [&] {
        auto made = day( Fog{ .mDensity = 0.0f } );
        World world( made->mDrawing.mApp, std::move( made->mScene ) );
        return made->Seen( world, 1.0f, 180.0f );
    }();
    // As thick as a wall, it is the color of the horizon behind it.
    {
        auto made = day( Fog{ .mDensity = 0.5f, .mFromSky = 1.0f } );
        World world( made->mDrawing.mApp, std::move( made->mScene ) );
        CHECK( glm::length( made->Seen( world, 1.0f, 180.0f ) - clear ) < 0.03f );
    }
    {
        auto made = day( Fog{ .mDensity = 0.5f } );
        World world( made->mDrawing.mApp, std::move( made->mScene ) );
        CHECK( Brightness( made->Seen( world, 1.0f, 180.0f ) ) < 0.02f );
    }
    {
        auto made = day( Fog{ .mDensity = 0.5f, .mSunGlow = 1.0f } );
        World world( made->mDrawing.mApp, std::move( made->mScene ) );
        const f32 towards = Brightness( made->Seen( world, 25.0f, 0.0f ) );
        const f32 aside = Brightness( made->Seen( world, 25.0f, 60.0f ) );
        const f32 away = Brightness( made->Seen( world, 25.0f, 180.0f ) );
        CHECK( towards > aside );
        CHECK( aside > away );
        CHECK( away > 0.02f );
    }
}

namespace
{
constexpr Color cBlack{ .mR = 0.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f };

// Black fog in a black world: what is seen is the light in it.
Fog Dark()
{
    return Fog{ .mColor = cBlack, .mDensity = 0.05f, .mFalloff = 0.0f };
}

struct Mist
{
    RenderFixture mDrawing{ cSize };
    Scene mScene;
    Entity mFog;
    Entity mEye;
    AssetId mBox = mDrawing.ImportModel( "models/box.glb", MakeBox( vec3( 1.0f ) ) );
    AssetId mPaint =
        mDrawing.ImportMaterial( "materials/paint.mat", R"({ "params": { "base_color": [0, 0, 0, 1] } })" );

    explicit Mist( const Fog& fog )
    {
        mDrawing.mView.SetBackground( nullopt );
        mEye = CreateChild( mScene, mScene.Root(), Make( "eye" ) );
        mScene.Add<Transform>( mEye );
        mScene.Add<Camera>( mEye );
        mFog = CreateChild( mScene, mScene.Root(), Make( "fog" ) );
        mScene.Add<Fog>( mFog, fog );
        mScene.Add<Sky>( mFog, Sky{ .mZenith = cBlack, .mHorizon = cBlack, .mGround = cBlack, .mSunSize = 0.0f } );
    }

    void AddSun( vec3 rotation )
    {
        const Entity sun = CreateChild( mScene, mScene.Root(), Make( "sun" ) );
        mScene.Add<Transform>( sun, Transform{ .mRotation = rotation } );
        mScene.Add<DirectionalLight>( sun, DirectionalLight{ .mColor = Color(), .mIntensity = 5.0f } );
    }

    void AddBox( string_view name, vec3 position, vec3 size )
    {
        const Entity box = CreateChild( mScene, mScene.Root(), Make( name ) );
        mScene.Add<Transform>( box, Transform{ .mPosition = position, .mScale = size } );
        mScene.Add<Model>( box, Model{ .mAsset = mBox, .mMaterials = { mPaint }, .mTint = {} } );
    }

    vec3 At( World& world, i32 x, i32 y ) { return ColorAt( mDrawing.Draw( world ), cSize, x, y ); }

    void SetShafts( bool on )
    {
        RendererOptions options = mDrawing.mRenderer.Options();
        options.mLightShafts = on;
        mDrawing.mRenderer.SetOptions( options );
    }
};
}

TEST_CASE( "What stands in the sun's way leaves its shadow in the fog, and only there" )
{
    Fog fog = Dark();
    fog.mSunGlow = 1.0f;
    Mist mist( fog );
    // Straight down, on a plate over what is on the left alone.
    mist.AddSun( vec3( glm::radians( -90.0f ), 0.0f, 0.0f ) );
    mist.AddBox( "plate", vec3( -50.0f, 20.0f, 0.0f ), vec3( 100.0f, 0.5f, 200.0f ) );
    World world( mist.mDrawing.mApp, std::move( mist.mScene ) );
    const vector<u8> shafts = mist.mDrawing.Draw( world );
    CHECK( mist.mDrawing.mView.Stats().mLightShafts );
    const f32 shaded = Brightness( ColorAt( shafts, cSize, 4, cSize / 2 ) );
    const f32 open = Brightness( ColorAt( shafts, cSize, cSize - 5, cSize / 2 ) );
    CHECK( open > 0.15f );
    CHECK( shaded < open * 0.35f );

    // Without the shafts it glows through the plate, and in the open as it
    // did.
    mist.SetShafts( false );
    const vector<u8> plain = mist.mDrawing.Draw( world );
    CHECK_FALSE( mist.mDrawing.mView.Stats().mLightShafts );
    CHECK( Brightness( ColorAt( plain, cSize, 4, cSize / 2 ) ) > open * 0.8f );
    CHECK( Brightness( ColorAt( plain, cSize, cSize - 5, cSize / 2 ) ) == doctest::Approx( open ).epsilon( 0.06 ) );
}

TEST_CASE( "Fog's glow is the same looked up as worked out, before a wall and against the sky" )
{
    Fog fog = Dark();
    fog.mSunGlow = 1.0f;
    fog.mDensity = 0.02f;
    fog.mFalloff = 0.05f;
    Mist mist( fog );
    mist.AddSun( vec3( glm::radians( -30.0f ), glm::radians( 150.0f ), 0.0f ) );
    // In the lower half, it throws its shadow away from the eye's side.
    mist.AddBox( "wall", vec3( 0.0f, -6.0f, -10.0f ), vec3( 40.0f, 10.0f, 1.0f ) );
    World world( mist.mDrawing.mApp, std::move( mist.mScene ) );
    const vector<u8> shafts = mist.mDrawing.Draw( world );
    mist.SetShafts( false );
    const vector<u8> plain = mist.mDrawing.Draw( world );
    for ( const i32 y : { 4, 20, 30 } )
        for ( const i32 x : { 6, 32, 58 } )
        {
            CAPTURE( x );
            CAPTURE( y );
            const f32 there = Brightness( ColorAt( plain, cSize, x, y ) );
            CHECK( there > 0.05f );
            CHECK( Brightness( ColorAt( shafts, cSize, x, y ) ) == doctest::Approx( there ).epsilon( 0.08 ) );
        }
}

TEST_CASE( "A spot light's cone is seen in fog that sends the lamps' light on, down to what stands in it" )
{
    Fog fog = Dark();
    fog.mLampGlow = 20.0f;
    Mist mist( fog );
    const Entity fogEntity = mist.mFog;
    const Entity lamp = CreateChild( mist.mScene, mist.mScene.Root(), Make( "lamp" ) );
    mist.mScene.Add<Transform>(
        lamp, Transform{ .mPosition = { 0.0f, 6.0f, -8.0f }, .mRotation = { glm::radians( -90.0f ), 0.0f, 0.0f } } );
    mist.mScene.Add<SpotLight>( lamp, SpotLight{ .mColor = Color(),
                                                 .mIntensity = 40.0f,
                                                 .mRange = 20.0f,
                                                 .mInnerAngle = 0.15f,
                                                 .mOuterAngle = 0.2f,
                                                 .mShadows = true } );
    // A plate across it, a little under the eye's height.
    mist.AddBox( "plate", vec3( 0.0f, -0.5f, -8.0f ), vec3( 5.0f, 0.2f, 5.0f ) );
    World world( mist.mDrawing.mApp, std::move( mist.mScene ) );
    const vector<u8> lit = mist.mDrawing.Draw( world );
    CHECK( mist.mDrawing.mView.Stats().mLightShafts );
    const f32 cone = Brightness( ColorAt( lit, cSize, cSize / 2, 16 ) );
    CHECK( cone > 0.1f );
    CHECK( Brightness( ColorAt( lit, cSize, 3, 16 ) ) < cone * 0.2f );
    CHECK( Brightness( ColorAt( lit, cSize, cSize / 2, 52 ) ) < cone * 0.2f );

    // A lamp may be left out of the fog alone.
    world.GetScene().Get<SpotLight>( lamp ).mFogShare = 0.0f;
    CHECK( Brightness( mist.At( world, cSize / 2, 16 ) ) < 0.02f );
    world.GetScene().Get<SpotLight>( lamp ).mFogShare = 1.0f;
    CHECK( Brightness( mist.At( world, cSize / 2, 16 ) ) == doctest::Approx( cone ).epsilon( 0.02 ) );

    world.GetScene().Get<Fog>( fogEntity ).mLampGlow = 0.0f;
    CHECK( Brightness( mist.At( world, cSize / 2, 16 ) ) < 0.02f );
    CHECK_FALSE( mist.mDrawing.mView.Stats().mLightShafts );
}

TEST_CASE( "A spot light opened wide lights the fog before it as a point light does, edge to edge" )
{
    // Cells its cone does not get to are passed over: none that it does may be.
    const auto drawn = []( bool spot ) {
        Fog fog = Dark();
        fog.mLampGlow = 20.0f;
        Mist mist( fog );
        const Entity lamp = CreateChild( mist.mScene, mist.mScene.Root(), Make( "lamp" ) );
        mist.mScene.Add<Transform>( lamp, Transform{ .mPosition = { -2.0f, 5.0f, -9.0f },
                                                     .mRotation = { glm::radians( -90.0f ), 0.0f, 0.0f } } );
        if ( spot )
            mist.mScene.Add<SpotLight>( lamp, SpotLight{ .mColor = Color(),
                                                         .mIntensity = 40.0f,
                                                         .mRange = 9.0f,
                                                         .mInnerAngle = 1.5f,
                                                         .mOuterAngle = 1.55f,
                                                         .mShadows = false } );
        else
            mist.mScene.Add<PointLight>(
                lamp, PointLight{ .mColor = Color(), .mIntensity = 40.0f, .mRange = 9.0f, .mShadows = false } );
        World world( mist.mDrawing.mApp, std::move( mist.mScene ) );
        return mist.mDrawing.Draw( world );
    };
    const vector<u8> spot = drawn( true ), point = drawn( false );
    f32 most = 0.0f;
    for ( i32 y = 20; y < cSize; y += 4 )
        for ( i32 x = 1; x < cSize; x += 4 )
        {
            CAPTURE( x );
            CAPTURE( y );
            const f32 there = Brightness( ColorAt( point, cSize, x, y ) );
            most = max( most, there );
            CHECK( glm::abs( Brightness( ColorAt( spot, cSize, x, y ) ) - there ) < 0.012f );
        }
    CHECK( most > 0.05f );
}

TEST_CASE( "A room's air does not have the light of the sky behind its walls" )
{
    // Light all around, and all of it the sky's: a wall as black as can be.
    Fog fog = Dark();
    fog.mDensity = 0.1f;
    fog.mFromSky = 1.0f;
    Mist mist( fog );
    const Color white;
    mist.mScene.Get<Sky>( mist.mFog ) =
        Sky{ .mZenith = white, .mHorizon = white, .mGround = white, .mLight = 0.0f, .mSunSize = 0.0f };
    mist.AddBox( "wall", vec3( 0.0f, 0.0f, -10.5f ), vec3( 40.0f, 40.0f, 1.0f ) );
    const Entity room = CreateChild( mist.mScene, mist.mScene.Root(), Make( "room" ) );
    mist.mScene.Add<Transform>( room );
    World world( mist.mDrawing.mApp, std::move( mist.mScene ) );
    const auto seen = [&] { return Brightness( mist.At( world, cSize / 2, cSize / 2 ) ); };
    const auto zone = [&]( vec3 position, vec3 size, f32 light, const Color& color ) {
        world.GetScene().Get<Transform>( room ).mPosition = position;
        world.GetScene().Get<SkyZone>( room ) =
            SkyZone{ .mSize = size, .mLight = light, .mColor = color, .mFade = 0.1f };
        return seen();
    };
    const f32 open = seen();
    CHECK( open > 0.6f );
    world.GetScene().Add<SkyZone>( room );
    const vec3 whole( 20.0f );
    CHECK( zone( vec3( 0.0f ), whole, 0.0f, cBlack ) < 0.02f );
    // What it lets in, and what light it has of its own.
    CHECK( zone( vec3( 0.0f ), whole, 1.0f, cBlack ) == doctest::Approx( open ).epsilon( 0.02 ) );
    const f32 some = zone( vec3( 0.0f ), whole, 0.3f, cBlack );
    CHECK( some > 0.1f );
    CHECK( some < open - 0.1f );
    CHECK( zone( vec3( 0.0f ), whole, 0.0f, white ) == doctest::Approx( open ).epsilon( 0.02 ) );
    // The air before a room is the open's, and there is none of it aside.
    const f32 before = zone( vec3( 0.0f, 0.0f, -7.5f ), vec3( 20.0f, 20.0f, 5.0f ), 0.0f, cBlack );
    CHECK( before > 0.1f );
    CHECK( before < open - 0.05f );
    CHECK( zone( vec3( 30.0f, 0.0f, 0.0f ), whole, 0.0f, cBlack ) == doctest::Approx( open ).epsilon( 0.02 ) );

    // Of two over each other the smaller one counts, once.
    zone( vec3( 0.0f ), whole, 0.0f, cBlack );
    const Entity window = CreateChild( world.GetScene(), world.GetScene().Root(), Make( "window" ) );
    world.GetScene().Add<Transform>( window, Transform{ .mPosition = { 0.0f, 0.0f, -7.5f } } );
    world.GetScene().Add<SkyZone>(
        window, SkyZone{ .mSize = { 10.0f, 10.0f, 5.0f }, .mLight = 1.0f, .mColor = cBlack, .mFade = 0.1f } );
    const f32 beyond = seen();
    CHECK( beyond > 0.1f );
    CHECK( beyond < open - 0.05f );
    world.GetScene().Get<SkyZone>( window ).mLight = 0.0f;
    CHECK( seen() < 0.02f );

    // With no shafts the sun's glow has no shadows, and stays out all the same.
    world.GetScene().Destroy( window );
    world.GetScene().Get<Fog>( mist.mFog ).mSunGlow = 1.0f;
    const Entity sun = CreateChild( world.GetScene(), world.GetScene().Root(), Make( "sun" ) );
    world.GetScene().Add<Transform>( sun, Transform{ .mRotation = { 0.0f, glm::radians( 180.0f ), 0.0f } } );
    world.GetScene().Add<DirectionalLight>( sun, DirectionalLight{ .mColor = Color(), .mIntensity = 5.0f } );
    mist.SetShafts( false );
    CHECK( seen() < 0.02f );
}

TEST_CASE( "Lamps gone out and faint ones do not take a bright one's place in the fog" )
{
    Fog fog = Dark();
    fog.mLampGlow = 20.0f;
    Mist mist( fog );
    const auto lamp = [&]( Scene& scene, string_view name, f32 intensity ) {
        const Entity entity = CreateChild( scene, scene.Root(), Make( name ) );
        scene.Add<Transform>( entity, Transform{ .mPosition = { 0.0f, 2.0f, -8.0f } } );
        scene.Add<PointLight>( entity, PointLight{ .mColor = Color(), .mIntensity = intensity, .mRange = 12.0f } );
    };
    // Whichever way the components go, there are more than a column takes
    // both before it and after.
    for ( i32 i = 0; i < 24; ++i )
        lamp( mist.mScene, format( "before_{}", i ), i % 2 == 0 ? 0.0f : 0.001f );
    lamp( mist.mScene, "bright", 8.0f );
    for ( i32 i = 0; i < 24; ++i )
        lamp( mist.mScene, format( "after_{}", i ), i % 2 == 0 ? 1e-6f : 0.002f );
    World world( mist.mDrawing.mApp, std::move( mist.mScene ) );
    const f32 crowded = Brightness( mist.At( world, cSize / 2, cSize / 2 ) );
    CHECK( crowded > 0.1f );

    Mist alone( fog );
    lamp( alone.mScene, "bright", 8.0f );
    World one( alone.mDrawing.mApp, std::move( alone.mScene ) );
    CHECK( crowded == doctest::Approx( Brightness( alone.At( one, cSize / 2, cSize / 2 ) ) ).epsilon( 0.03 ) );
}
#endif
