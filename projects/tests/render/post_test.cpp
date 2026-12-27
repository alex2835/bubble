// What a picture goes through after its surfaces are drawn, and the fog
// they are seen through: edges smoothed by several samples a pixel, the
// glow around bright things, exposure and colors, fog by distance and
// height. Not on the web, as gpu_test.cpp.
#ifndef __EMSCRIPTEN__
#include "render/render_fixture.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr i32 cSize = 64;

void AddEye( Scene& scene, vec3 position = vec3( 0.0f ) )
{
    const Entity eye = CreateChild( scene, scene.Root(), Make( "eye" ) );
    scene.Add<Transform>( eye, Transform{ .mPosition = position } );
    scene.Add<Camera>( eye );
}

// A box that shines white by itself and is black otherwise.
void AddLamp( RenderFixture& f, Scene& scene, vec3 position, f32 size, f32 strength )
{
    const Entity lamp = CreateChild( scene, scene.Root(), Make( "lamp" ) );
    scene.Add<Transform>( lamp, Transform{ .mPosition = position } );
    const string json = format( R"({{ "params": {{ "base_color": [ 0, 0, 0, 1 ], "emissive": [ 1, 1, 1 ],
                                                   "emissive_strength": {}, "roughness": 1 }} }})",
                                strength );
    scene.Add<Model>( lamp, Model{ .mAsset = f.ImportModel( "models/lamp.glb", MakeBox( vec3( size ) ) ),
                                   .mMaterials = { f.ImportMaterial( "materials/lamp.mat", json ) },
                                   .mTint = {} } );
}

template <typename T>
void AddOne( Scene& scene, const T& component )
{
    scene.Add<T>( CreateChild( scene, scene.Root(), Make( "effect" ) ), component );
}

f32 Bright( vec3 color )
{
    return ( color.r + color.g + color.b ) / 3.0f;
}
}

TEST_CASE( "A view drawn at a share of its size fills its target all the same" )
{
    // How much of the picture the lamp takes, and where its middle is.
    const auto lampAt = []( f32 scale ) {
        RenderFixture f( cSize );
        f.mView.SetBackground( Color{ .mR = 0.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f } );
        f.mView.SetScale( scale );
        Scene scene;
        AddEye( scene );
        AddLamp( f, scene, vec3( 1.0f, 0.5f, -5.0f ), 1.0f, 4.0f );
        World world( f.mApp, std::move( scene ) );
        const vector<u8> pixels = f.Draw( world );
        vec3 found( 0.0f );
        for ( i32 y = 0; y < cSize; ++y )
            for ( i32 x = 0; x < cSize; ++x )
                found += vec3( x, y, 1 ) * Bright( ColorAt( pixels, cSize, x, y ) );
        return vec3( found.x / found.z, found.y / found.z, found.z );
    };
    const vec3 whole = lampAt( 1.0f );
    REQUIRE( whole.z > 50.0f );
    for ( const f32 scale : { 0.5f, 1.5f } )
    {
        CAPTURE( scale );
        const vec3 scaled = lampAt( scale );
        CHECK( abs( scaled.x - whole.x ) < 1.0f );
        CHECK( abs( scaled.y - whole.y ) < 1.0f );
        CHECK( scaled.z == doctest::Approx( whole.z ).epsilon( 0.25 ) );
    }
}

TEST_CASE( "A slanted edge is smoothed: some of its pixels are between the two sides" )
{
    const auto between = []( u32 samples ) {
        RenderFixture f( cSize );
        Renderer renderer( *f.mGpu, f.mAssets, RendererOptions{ .mSky = {}, .mSamples = samples } );
        f.mView.SetBackground( Color{ .mR = 0.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f } );
        Scene scene;
        AddEye( scene );
        AddLamp( f, scene, vec3( 0.0f, 0.0f, -4.0f ), 2.0f, 4.0f );
        World world( f.mApp, std::move( scene ) );
        world.GetScene().Get<Transform>( *TryResolve( world.GetScene(), EntityPath{ Make( "/lamp" ) } ) ).mRotation.z =
            0.3f;
        vector<u8> pixels;
        for ( u32 frame = 0; frame < 8; ++frame )
        {
            world.Frame( 1.0 / 60.0 );
            f.mApp.GetJobs().RunMainQueue();
            const RenderScene& drawn = world.Get<RenderScene>();
            Required( f.mGpu->TryCheckNow( [&] {
                renderer.Draw( f.mView, drawn, drawn.mCameras.front(),
                               RenderTarget{ .mView = f.mTarget.View(),
                                             .mSize = f.mTarget.Size(),
                                             .mFormat = f.mTarget.Format() } );
            } ) );
            f.mGpu->Poll();
        }
        pixels = Required( f.mGpu->TryReadRgba8( f.mTarget ) );
        u32 count = 0;
        for ( i32 y = 0; y < cSize; ++y )
            for ( i32 x = 0; x < cSize; ++x )
            {
                const f32 bright = Bright( ColorAt( pixels, cSize, x, y ) );
                count += bright > 0.1f and bright < 0.9f ? 1 : 0;
            }
        // Its middle is the lamp's, whatever the edges are.
        CHECK( Bright( ColorAt( pixels, cSize, cSize / 2, cSize / 2 ) ) > 0.9f );
        return count;
    };
    CHECK( between( 1 ) == 0 );
    CHECK( between( 4 ) > 20 );
}

TEST_CASE( "The GPU's passes are timed by their labels, once someone asks" )
{
    RenderFixture f( cSize );
    Scene scene;
    AddEye( scene );
    AddLamp( f, scene, vec3( 0.0f, 0.0f, -4.0f ), 1.0f, 4.0f );
    World world( f.mApp, std::move( scene ) );
    f.Draw( world );
    CHECK_FALSE( f.mGpu->TryTimings() );
    if ( not f.mGpu->StartTimings() )
        return; // No clock on this one.
    CHECK( f.mGpu->TryTimings()->Describe() == "the GPU timed no frame" );
    f.Draw( world );
    // Read back after the frames: every time has come by then.
    const string text = f.mGpu->TryTimings()->Describe();
    CAPTURE( text );
    CHECK( text.starts_with( "the GPU: " ) );
    const size_t surfaces = text.find( "\n  surfaces  " );
    REQUIRE( surfaces != string::npos );
    CHECK( text.find( "\n  tonemap  " ) != string::npos );
    // Once a frame.
    CHECK( text.find( " 1.00 ", surfaces ) < text.find( '\n', surfaces + 1 ) );
}

TEST_CASE( "What is brighter than the threshold glows onto the dark around it, what is not does not" )
{
    // How bright it is a few pixels off the lamp's edge.
    const auto beside = []( f32 strength, opt<PostProcess> postMaybe ) {
        RenderFixture f( cSize );
        f.mView.SetBackground( Color{ .mR = 0.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f } );
        Scene scene;
        AddEye( scene );
        AddLamp( f, scene, vec3( 0.0f, 0.0f, -4.0f ), 1.0f, strength );
        if ( postMaybe )
            AddOne( scene, *postMaybe );
        World world( f.mApp, std::move( scene ) );
        const vector<u8> pixels = f.Draw( world );
        CHECK( Bright( ColorAt( pixels, cSize, cSize / 2, cSize / 2 ) ) > 0.4f );
        return Bright( ColorAt( pixels, cSize, cSize / 2 + 14, cSize / 2 ) );
    };
    const PostProcess glow{ .mBloom = 1.0f };
    CHECK( beside( 8.0f, nullopt ) < 0.02f );
    CHECK( beside( 8.0f, glow ) > 0.1f );
    CHECK( beside( 0.4f, glow ) < 0.02f );
    // Exposed twice and twice again as bright, it is over the threshold.
    CHECK( beside( 0.4f, PostProcess{ .mExposure = 4.0f, .mBloom = 1.0f } ) > 0.1f );
}

TEST_CASE( "Exposure is in stops, saturation 0 is grey, a vignette darkens the corners alone" )
{
    const auto drawn = []( opt<PostProcess> postMaybe ) {
        RenderFixture f( cSize );
        f.mView.SetBackground( Color{ .mR = 0.5f, .mG = 0.3f, .mB = 0.2f, .mA = 1.0f } );
        Scene scene;
        AddEye( scene );
        if ( postMaybe )
            AddOne( scene, *postMaybe );
        World world( f.mApp, std::move( scene ) );
        const vector<u8> pixels = f.Draw( world, 2 );
        return pair<vec3, vec3>( ColorAt( pixels, cSize, cSize / 2, cSize / 2 ), ColorAt( pixels, cSize, 0, 0 ) );
    };
    const vec3 plain = drawn( nullopt ).first;
    CHECK( glm::length( drawn( PostProcess() ).first - plain ) < 0.01f );
    CHECK( Bright( drawn( PostProcess{ .mExposure = 1.0f } ).first ) > Bright( plain ) + 0.1f );
    CHECK( Bright( drawn( PostProcess{ .mExposure = -1.0f } ).first ) < Bright( plain ) - 0.1f );
    const vec3 grey = drawn( PostProcess{ .mSaturation = 0.0f } ).first;
    CHECK( grey.r == doctest::Approx( grey.b ).epsilon( 0.02 ) );
    CHECK( grey.r > 0.2f );
    const auto [middle, corner] = drawn( PostProcess{ .mVignette = 1.0f } );
    CHECK( glm::length( middle - plain ) < 0.01f );
    CHECK( Bright( corner ) < Bright( plain ) * 0.5f );
}

TEST_CASE( "Fog takes what is far into its color, not what is before its start, and thins over its height" )
{
    const Fog red{ .mColor = Color{ .mR = 1.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f }, .mDensity = 0.1f };
    // The middle of a white lamp before an eye at a height.
    const auto seen = []( f32 distance, f32 height, opt<Fog> fogMaybe ) {
        RenderFixture f( cSize );
        Scene scene;
        AddEye( scene, vec3( 0.0f, height, 0.0f ) );
        AddLamp( f, scene, vec3( 0.0f, height, -distance ), distance * 0.5f, 1.0f );
        if ( fogMaybe )
            AddOne( scene, *fogMaybe );
        World world( f.mApp, std::move( scene ) );
        return ColorAt( f.Draw( world ), cSize, cSize / 2, cSize / 2 );
    };
    const vec3 clear = seen( 40.0f, 0.0f, nullopt );
    CHECK( clear.g > 0.7f );
    CHECK( seen( 2.0f, 0.0f, red ).g > 0.6f );
    CHECK( seen( 40.0f, 0.0f, red ).g < 0.3f );
    CHECK( seen( 40.0f, 0.0f, red ).r > 0.7f );
    Fog late = red;
    late.mStart = 60.0f;
    CHECK( glm::length( seen( 40.0f, 0.0f, late ) - clear ) < 0.01f );
    // High over it the air is clear, unless it does not thin.
    CHECK( glm::length( seen( 40.0f, 100.0f, red ) - clear ) < 0.02f );
    Fog even = red;
    even.mFalloff = 0.0f;
    CHECK( seen( 40.0f, 100.0f, even ).g < 0.3f );
}

TEST_CASE( "Fog hides the sky at the horizon and thins overhead, as much as it is told to" )
{
    const auto up = []( f32 pitch, f32 share ) {
        RenderFixture f( cSize );
        f.mView.SetBackground( nullopt );
        Scene scene;
        const Entity eye = CreateChild( scene, scene.Root(), Make( "eye" ) );
        scene.Add<Transform>( eye, Transform{ .mRotation = { pitch, 0.0f, 0.0f } } );
        scene.Add<Camera>( eye );
        const Color blue{ .mR = 0.0f, .mG = 0.0f, .mB = 1.0f, .mA = 1.0f };
        AddOne( scene, Sky{ .mZenith = blue, .mHorizon = blue, .mGround = blue } );
        AddOne( scene, Fog{ .mColor = Color{ .mR = 1.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f },
                            .mDensity = 0.02f,
                            .mSky = share } );
        World world( f.mApp, std::move( scene ) );
        return ColorAt( f.Draw( world, 2 ), cSize, cSize / 2, cSize / 2 );
    };
    const vec3 horizon = up( 0.0f, 1.0f );
    CHECK( horizon.r > horizon.b );
    const vec3 overhead = up( glm::radians( 80.0f ), 1.0f );
    CHECK( overhead.b > overhead.r );
    const vec3 untouched = up( 0.0f, 0.0f );
    CHECK( untouched.r < 0.05f );
}
#endif
