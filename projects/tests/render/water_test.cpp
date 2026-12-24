// Water: a flat surface that shows its bottom and mirrors what stands over
// it. Not on the web, as gpu_test.cpp.
#ifndef __EMSCRIPTEN__
#include "bubble/render/water.hpp"
#include "render/render_fixture.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr i32 cSize = 96;
constexpr Color cWhite{ .mR = 1.0f, .mG = 1.0f, .mB = 1.0f, .mA = 1.0f };
constexpr Color cBlack{ .mR = 0.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f };

// A white bottom that lies level at 0, the water a meter over it, the sky
// and the light even all around; the eye looks straight down at first.
struct Pool : RenderFixture
{
    Scene mScene;
    Entity mEye;
    Entity mBottom;
    Entity mWater;

    Pool() : RenderFixture( cSize )
    {
        mScene.Add<Sky>( Child( "sky" ), Sky{ .mZenith = cWhite, .mHorizon = cWhite, .mGround = cWhite } );
        mEye = Child( "eye" );
        mScene.Add<Transform>( mEye,
                               Transform{ .mPosition = { 0.0f, 6.0f, 0.0f }, .mRotation = { -1.5707963f, 0, 0 } } );
        mScene.Add<Camera>( mEye );
        mBottom = AddModel( "bottom", MakePlane( 40.0f ), vec3( 0.0f ), "[ 0.8, 0.8, 0.8, 1 ]" );
        mWater = Child( "water" );
        mScene.Add<Transform>( mWater, Transform{ .mPosition = { 0.0f, 1.0f, 0.0f } } );
    }

    Entity Child( string_view name ) { return CreateChild( mScene, mScene.Root(), Make( name ) ); }

    Entity AddModel( string_view name, const ModelAsset& model, vec3 position, string_view color )
    {
        const AssetId material =
            ImportMaterial( format( "materials/{}.mat", name ),
                            format( R"({{ "params": {{ "base_color": {}, "roughness": 1 }} }})", color ) );
        const Entity entity = Child( name );
        mScene.Add<Transform>( entity, Transform{ .mPosition = position } );
        mScene.Add<Model>( entity, Model{ .mAsset = ImportModel( format( "models/{}.glb", name ), model ),
                                          .mMaterials = { material },
                                          .mTint = {} } );
        return entity;
    }

    // Still, of the green of its depths alone.
    static Water Still( f32 clarity )
    {
        return Water{ .mWidth = 40.0f,
                      .mLength = 40.0f,
                      .mColor = { .mR = 0.1f, .mG = 0.5f, .mB = 0.1f, .mA = 1.0f },
                      .mClarity = clarity,
                      .mWaves = 0.0f,
                      .mFoam = 0.0f };
    }
};

vec3 Middle( const vector<u8>& pixels )
{
    return ColorAt( pixels, cSize, cSize / 2, cSize / 2 );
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

TEST_CASE( "The bottom shows through water, the less the deeper, and what is left is the water's color" )
{
    Pool f;
    World world( f.mApp, std::move( f.mScene ) );
    Scene& scene = world.GetScene();
    const vec3 dry = Middle( f.Draw( world ) );
    CHECK( f.mView.Stats().mWaters == 0 );

    scene.Add<Water>( f.mWater, Pool::Still( 60.0f ) );
    const vec3 clear = Middle( f.Draw( world ) );
    CHECK( f.mView.Stats().mWaters == 1 );
    CHECK( glm::distance( clear, dry ) < 0.12f );

    // As murky as it is deep.
    scene.Get<Water>( f.mWater ).mClarity = 1.0f;
    const vec3 murky = Middle( f.Draw( world ) );
    CHECK( murky.r < clear.r - 0.1f );
    CHECK( murky.g > murky.r + 0.05f );

    // No bottom to be seen: its own color.
    scene.Get<Transform>( f.mBottom ).mPosition.y = -20.0f;
    const vec3 deep = Middle( f.Draw( world ) );
    CHECK( deep.r < murky.r );
    CHECK( deep.g > deep.r * 1.4f );
    CHECK( deep.b < deep.g );
}

TEST_CASE( "Water ends at its width and length, under its transform, and takes nothing where it is not in view" )
{
    Pool f;
    f.mScene.Add<Water>( f.mWater, Pool::Still( 0.3f ) );
    f.mScene.Get<Water>( f.mWater ).mWidth = 2.0f;
    f.mScene.Get<Transform>( f.mWater ).mScale = vec3( 1.0f, 1.0f, 0.05f );
    World world( f.mApp, std::move( f.mScene ) );
    Scene& scene = world.GetScene();
    // Two meters square; the picture is about five and three quarters across.
    const vector<u8> pixels = f.Draw( world );
    const auto wet = [&]( i32 x, i32 y ) {
        const vec3 color = ColorAt( pixels, cSize, x, y );
        return color.g > color.r * 1.2f;
    };
    CHECK( wet( 48, 48 ) );
    CHECK( wet( 36, 60 ) );
    CHECK_FALSE( wet( 15, 48 ) );
    CHECK_FALSE( wet( 48, 80 ) );

    // Under the ground is not out of the view, behind the eye is.
    scene.Get<Transform>( f.mWater ).mPosition = { 0.0f, 9.0f, 0.0f };
    static_cast<void>( f.Draw( world ) );
    CHECK( f.mView.Stats().mWaters == 0 );
}

TEST_CASE( "Water mirrors what stands over it, more the lower one looks, and ripples spoil the picture" )
{
    Pool f;
    f.mScene.Get<Transform>( f.mBottom ).mPosition.y = -10.0f;
    f.mScene.Add<Water>( f.mWater, Pool::Still( 1.0f ) );
    f.mScene.Get<Water>( f.mWater ).mColor = cBlack;
    // A red wall past the water's middle, the eye low over the water.
    static_cast<void>(
        f.AddModel( "wall", MakeBox( vec3( 30.0f, 6.0f, 1.0f ) ), { 0.0f, 4.0f, -8.0f }, "[ 0.9, 0.05, 0.05, 1 ]" ) );
    f.mScene.Get<Transform>( f.mEye ) =
        Transform{ .mPosition = { 0.0f, 2.0f, 4.0f }, .mRotation = { -0.1f, 0.0f, 0.0f } };
    World world( f.mApp, std::move( f.mScene ) );
    Scene& scene = world.GetScene();
    const vector<u8> pixels = f.Draw( world );
    // The wall stands up the picture's upper part; its mirrored self is
    // under the line where they meet.
    const vec3 wall = ColorAt( pixels, cSize, 48, 30 );
    REQUIRE( wall.r > wall.g * 2.0f );
    const vec3 mirrored = ColorAt( pixels, cSize, 48, 56 );
    CHECK( mirrored.r > mirrored.g * 1.5f );
    CHECK( mirrored.r > 0.1f );
    CHECK( mirrored.r < wall.r );

    CHECK( Unlike( pixels, f.Draw( world, 20 ) ) == 0.0f );
    scene.Get<Water>( f.mWater ).mWaves = 1.0f;
    const vector<u8> rippled = f.Draw( world );
    CHECK( Unlike( pixels, rippled ) > 1.0f );
    // They run on by themselves, wind or none.
    CHECK( Unlike( rippled, f.Draw( world, 20 ) ) > 0.5f );
}

TEST_CASE( "What stands before the water leaves no copies of itself in what the water mirrors" )
{
    Pool f;
    f.mScene.Get<Transform>( f.mBottom ).mPosition.y = -10.0f;
    f.mScene.Add<Water>( f.mWater, Pool::Still( 1.0f ) );
    f.mScene.Get<Water>( f.mWater ).mColor = cBlack;
    static_cast<void>(
        f.AddModel( "wall", MakeBox( vec3( 30.0f, 6.0f, 1.0f ) ), { 0.0f, 4.0f, -8.0f }, "[ 0.9, 0.05, 0.05, 1 ]" ) );
    // Between the eye and the wall, over the picture's middle; the water
    // mirrors its underside in the picture's lowest rows alone.
    const Entity near = f.AddModel( "near", MakeBox( vec3( 0.4f ) ), { 0.0f, 20.0f, 1.0f }, "[ 0.05, 0.9, 0.05, 1 ]" );
    f.mScene.Get<Transform>( f.mEye ) =
        Transform{ .mPosition = { 0.0f, 2.0f, 4.0f }, .mRotation = { -0.1f, 0.0f, 0.0f } };
    World world( f.mApp, std::move( f.mScene ) );
    Scene& scene = world.GetScene();
    const vector<u8> without = f.Draw( world );
    scene.Get<Transform>( near ).mPosition.y = 2.4f;
    const vector<u8> with = f.Draw( world );
    f32 seen = 0.0f;
    f32 most = 0.0f;
    for ( i32 y = 0; y < cSize; ++y )
    {
        const vec3 color = ColorAt( with, cSize, 48, y );
        if ( color.g > color.r )
            seen = static_cast<f32>( y );
    }
    // The box is in the picture, above the water.
    REQUIRE( seen > 5.0f );
    CHECK( seen < 44.0f );
    for ( i32 y = 50; y < 84; ++y )
        for ( i32 x = 30; x < 66; ++x )
            most = glm::max( most, glm::distance( ColorAt( with, cSize, x, y ), ColorAt( without, cSize, x, y ) ) );
    CHECK( most < 0.08f );
}

TEST_CASE( "A tree on the near shore changes nothing in the water behind it" )
{
    Pool f;
    f.mScene.Get<Transform>( f.mBottom ).mPosition.y = -10.0f;
    // The water begins four meters before the eye; a red shore past it, the
    // white sky over that.
    f.mScene.Add<Water>( f.mWater, Pool::Still( 1.0f ) );
    f.mScene.Get<Water>( f.mWater ).mColor = cBlack;
    f.mScene.Get<Transform>( f.mWater ).mPosition = { 0.0f, 1.0f, -20.0f };
    static_cast<void>(
        f.AddModel( "shore", MakeBox( vec3( 80.0f, 6.0f, 1.0f ) ), { 0.0f, 2.0f, -24.0f }, "[ 0.9, 0.05, 0.05, 1 ]" ) );
    // A trunk with a crown up past the picture's edge.
    const Entity trunk =
        f.AddModel( "trunk", MakeBox( vec3( 0.1f, 14.0f, 0.1f ) ), { 0.3f, 4.0f, 0.4f }, "[ 0.05, 0.9, 0.05, 1 ]" );
    const Entity crown =
        f.AddModel( "crown", MakeBox( vec3( 1.0f, 10.0f, 0.3f ) ), { 0.3f, 6.7f, 0.4f }, "[ 0.05, 0.9, 0.05, 1 ]" );
    World world( f.mApp, std::move( f.mScene ) );
    Scene& scene = world.GetScene();
    // The higher, the steeper down.
    for ( const f32 height : { 2.0f, 3.0f, 5.0f } )
    {
        CAPTURE( height );
        scene.Get<Transform>( f.mEye ) =
            Transform{ .mPosition = { 0.0f, height, 4.0f }, .mRotation = { -0.12f * height, 0.0f, 0.0f } };
        scene.Get<Transform>( trunk ).mPosition.y = 4.0f;
        scene.Get<Transform>( crown ).mPosition.y = 6.7f;
        const vector<u8> with = f.Draw( world );
        CHECK( f.mView.Stats().mWaters == 1 );
        scene.Get<Transform>( trunk ).mPosition.y = 400.0f;
        scene.Get<Transform>( crown ).mPosition.y = 400.0f;
        const vector<u8> without = f.Draw( world );
        const auto tree = [&]( i32 x, i32 y ) {
            if ( x < 0 or y < 0 or x >= cSize or y >= cSize )
                return false;
            const vec3 color = ColorAt( with, cSize, x, y );
            return color.g > color.r + 0.1f;
        };
        i32 trees = 0;
        i32 changed = 0;
        for ( i32 y = 0; y < cSize; ++y )
            for ( i32 x = 0; x < cSize; ++x )
            {
                // Its own pixels, and those it has a part of.
                if ( tree( x, y ) or tree( x - 1, y ) or tree( x + 1, y ) or tree( x, y - 1 ) or tree( x, y + 1 ) )
                    ++trees;
                else if ( glm::distance( ColorAt( with, cSize, x, y ), ColorAt( without, cSize, x, y ) ) > 0.08f )
                    ++changed;
            }
        CHECK( trees > 200 );
        CHECK( changed <= 10 );
    }
}

TEST_CASE( "A ring spreads on the water from where it was touched and is gone in a while" )
{
    Pool f;
    f.mScene.Add<Water>( f.mWater, Pool::Still( 60.0f ) );
    static_cast<void>(
        f.AddModel( "tiles", MakeBox( vec3( 0.3f, 0.02f, 9.0f ) ), { 0.5f, 0.0f, 0.0f }, "[ 0.05, 0.05, 0.05, 1 ]" ) );
    World world( f.mApp, std::move( f.mScene ) );
    const vector<u8> still = f.Draw( world );
    world.Get<WaterRings>().Add( { 0.0f, 1.0f, 0.0f }, 1.0f );
    CHECK( Unlike( still, f.Draw( world ) ) > 0.0f );
    for ( i32 frame = 0; frame < 60; ++frame )
        world.Frame( 0.1f );
    CHECK( Unlike( still, f.Draw( world ) ) == 0.0f );
    // None of no strength, and one too many takes the faintest's place.
    world.Get<WaterRings>().Add( { 0.0f, 1.0f, 0.0f }, 0.0f );
    world.Frame( 0.01f );
    CHECK( world.Get<RenderScene>().mWaterRings.empty() );
    for ( u32 ring = 0; ring < WaterRings::cMost + 5; ++ring )
        world.Get<WaterRings>().Add( { 0.0f, 1.0f, 0.0f }, 0.1f + 0.01f * static_cast<f32>( ring ) );
    world.Frame( 0.01f );
    CHECK( world.Get<RenderScene>().mWaterRings.size() == WaterRings::cMost );
}

TEST_CASE( "An eye under water sees through it as far as it is clear" )
{
    Pool f;
    f.mScene.Get<Transform>( f.mWater ).mPosition.y = 8.0f;
    f.mScene.Add<Water>( f.mWater, Pool::Still( 60.0f ) );
    World world( f.mApp, std::move( f.mScene ) );
    Scene& scene = world.GetScene();
    // Six meters over the bottom, two under the surface.
    const vec3 clear = Middle( f.Draw( world ) );
    scene.Get<Water>( f.mWater ).mClarity = 6.0f;
    const vec3 murky = Middle( f.Draw( world ) );
    CHECK( clear.r > murky.r + 0.1f );
    CHECK( murky.g > murky.r + 0.05f );
    // Right over the surface, which is nearer than the picture begins, it
    // sees what it would right under it: no clear hole in the water.
    scene.Get<Transform>( f.mWater ).mPosition.y = 6.04f;
    const vec3 below = Middle( f.Draw( world ) );
    scene.Get<Transform>( f.mWater ).mPosition.y = 5.96f;
    const vec3 over = Middle( f.Draw( world ) );
    CHECK( glm::distance( below, over ) < 0.03f );
    // Beside it, it is not in it.
    scene.Get<Transform>( f.mWater ).mPosition.x = 60.0f;
    const vec3 dry = Middle( f.Draw( world ) );
    CHECK( dry.r > clear.r );
    CHECK( glm::abs( dry.r - dry.g ) < 0.02f );
}

TEST_CASE( "Water foams where it is shallow" )
{
    Pool f;
    f.mScene.Get<Transform>( f.mWater ).mPosition.y = 0.05f;
    f.mScene.Add<Water>( f.mWater, Pool::Still( 1.0f ) );
    World world( f.mApp, std::move( f.mScene ) );
    Scene& scene = world.GetScene();
    const vector<u8> still = f.Draw( world );
    scene.Get<Water>( f.mWater ).mFoam = 0.5f;
    CHECK( Unlike( still, f.Draw( world ) ) > 0.3f );
    // Over the deep there is none.
    scene.Get<Transform>( f.mBottom ).mPosition.y = -3.0f;
    const vector<u8> deep = f.Draw( world );
    scene.Get<Water>( f.mWater ).mFoam = 0.0f;
    CHECK( Unlike( deep, f.Draw( world ) ) == 0.0f );
}
#endif
