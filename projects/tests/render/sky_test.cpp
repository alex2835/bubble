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

namespace
{
// A house seen from in front - its eye at z 8, looking down -Z -, a slab each
// for the back wall at z -2, the roof and the floor going on out through
// the open front, in a white sky and no sun: what is lit is lit by the sky.
struct House
{
    RenderFixture mDrawing{ cSize };
    AssetId mBox = mDrawing.ImportModel( "models/box.glb", MakeBox( vec3( 1.0f ) ) );
    AssetId mPaint = mDrawing.ImportMaterial( "materials/paint.mat", R"({ "params": { "roughness": 1 } })" );

    void Slab( Scene& scene, vec3 position, vec3 size )
    {
        const Entity slab = CreateChild( scene, scene.Root(), Make( "slab" ) );
        scene.Add<Transform>( slab, Transform{ .mPosition = position, .mScale = size } );
        scene.Add<Model>( slab, Model{ .mAsset = mBox, .mMaterials = { mPaint }, .mTint = {} } );
    }

    // The brightness at the middle of the picture, seen from `from` down
    // `angles`, with the zones given.
    f32 See( const vector<pair<Transform, SkyZone>>& zones, vec3 from, vec3 angles )
    {
        Scene scene;
        const Color white;
        AddSky( scene, Sky{ .mZenith = white, .mHorizon = white, .mGround = white, .mIntensity = 0.5f } );
        Slab( scene, vec3( 0.0f, 1.5f, -2.1f ), vec3( 4.0f, 3.4f, 0.2f ) );
        Slab( scene, vec3( 0.0f, 3.1f, 0.0f ), vec3( 4.0f, 0.2f, 4.0f ) );
        Slab( scene, vec3( 0.0f, -0.1f, 0.0f ), vec3( 20.0f, 0.2f, 20.0f ) );
        for ( const auto& [placed, zone] : zones )
        {
            const Entity entity = CreateChild( scene, scene.Root(), Make( "zone" ) );
            scene.Add<Transform>( entity, placed );
            scene.Add<SkyZone>( entity, zone );
        }
        const Entity eye = AddEye( scene, from, 0.0f );
        scene.Get<Transform>( eye ).mRotation = angles;
        World world( mDrawing.mApp, std::move( scene ) );
        const vector<u8> pixels = mDrawing.Draw( world );
        return ColorAt( pixels, cSize, cSize / 2, cSize / 2 ).g;
    }
};

constexpr Color cBlack{ .mR = 0.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f };
const vec3 cDown( glm::radians( -90.0f ), 0.0f, 0.0f );
const vec3 cUp( glm::radians( 90.0f ), 0.0f, 0.0f );
const vec3 cBack( 0.0f, glm::radians( 180.0f ), 0.0f );
}

TEST_CASE( "A sky zone keeps the sky out of a room: off its walls' inner sides and not their outer ones" )
{
    House house;
    const vector<pair<Transform, SkyZone>> none;
    // The room between the slabs, open in front.
    const vector<pair<Transform, SkyZone>> room{ {
        Transform{ .mPosition = { 0.0f, 1.5f, 0.0f } },
        SkyZone{ .mSize = { 4.0f, 3.0f, 4.0f }, .mLight = 0.0f, .mColor = cBlack, .mFade = 0.5f },
    } };
    const vec3 inside( 0.0f, 1.5f, 0.0f );
    CHECK( house.See( none, inside, cDown ) > 0.4f );
    // Its floor, ceiling and back wall.
    CHECK( house.See( room, inside, cDown ) < 0.02f );
    CHECK( house.See( room, inside, cUp ) < 0.02f );
    CHECK( house.See( room, inside, vec3( 0.0f ) ) < 0.02f );
    // The roof, the back wall from behind and the ground away from it are
    // as they were.
    const f32 open = house.See( none, vec3( 0.0f, 6.0f, 0.0f ), cDown );
    CHECK( house.See( room, vec3( 0.0f, 6.0f, 0.0f ), cDown ) == doctest::Approx( open ).epsilon( 0.02 ) );
    CHECK( house.See( room, vec3( 0.0f, 1.5f, -5.0f ), cBack ) == doctest::Approx( open ).epsilon( 0.02 ) );
    CHECK( house.See( room, vec3( 0.0f, 1.5f, 3.0f ), cDown ) == doctest::Approx( open ).epsilon( 0.02 ) );
    // On the way out, between.
    const f32 threshold = house.See( room, vec3( 0.0f, 1.5f, 2.25f ), cDown );
    CHECK( threshold > 0.05f );
    CHECK( threshold < open - 0.05f );
}

TEST_CASE( "A zone lets in what it says, has light of its own, turns and grows with its entity, a smaller one within" )
{
    House house;
    const vec3 inside( 0.0f, 1.5f, 0.0f );
    const Transform placed{ .mPosition = { 0.0f, 1.5f, 0.0f } };
    const auto floor = [&]( const Transform& transform, const SkyZone& zone ) {
        return house.See( { { transform, zone } }, inside, cDown );
    };
    const f32 dark = floor( placed, SkyZone{ .mColor = cBlack } );
    const f32 half = floor( placed, SkyZone{ .mLight = 0.5f, .mColor = cBlack } );
    const f32 full = floor( placed, SkyZone{ .mLight = 1.0f, .mColor = cBlack } );
    CHECK( dark < half - 0.1f );
    CHECK( half < full - 0.1f );
    CHECK( floor( placed, SkyZone{} ) > dark + 0.05f );

    // A long thin box along X reaches the floor under the eye at x 3 only
    // as it lies, turned a quarter only at z.
    const SkyZone thin{ .mSize = { 1.0f, 3.0f, 1.0f }, .mColor = cBlack, .mFade = 0.1f };
    const Transform wide{ .mPosition = placed.mPosition, .mScale = { 8.0f, 1.0f, 1.0f } };
    Transform turned = wide;
    turned.mRotation.y = glm::radians( 90.0f );
    const vec3 aside( 3.0f, 1.5f, 0.0f );
    CHECK( house.See( { { wide, thin } }, aside, cDown ) < 0.02f );
    CHECK( house.See( { { turned, thin } }, aside, cDown ) > 0.4f );

    // Whichever is first: the smaller one's light under a window.
    const pair<Transform, SkyZone> room{ placed, SkyZone{ .mColor = cBlack } };
    const pair<Transform, SkyZone> window{ placed, SkyZone{ .mSize = vec3( 1.0f, 3.0f, 1.0f ), .mLight = 1.0f } };
    CHECK( house.See( { room, window }, inside, cDown ) > 0.4f );
    CHECK( house.See( { window, room }, inside, cDown ) > 0.4f );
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
