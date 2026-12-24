// Ambient occlusion: the ground by a wall darkened and the open ground
// not, from the sky's light alone, at any size of the picture, what is
// transparent left as it is. Not on the web, as gpu_test.cpp.
#ifndef __EMSCRIPTEN__
#include "render/render_fixture.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr i32 cSize = 128;

struct Yard : RenderFixture
{
    explicit Yard() : RenderFixture( cSize ) {}

    Entity Add( Scene& scene, string_view name, const ModelAsset& model, vec3 position, const string& params )
    {
        const Entity entity = CreateChild( scene, scene.Root(), Make( name ) );
        scene.Add<Transform>( entity, Transform{ .mPosition = position } );
        scene.Add<Model>( entity, Model{ .mAsset = ImportModel( format( "models/{}.glb", name ), model ),
                                         .mMaterials = { ImportMaterial( format( "materials/{}.mat", name ), params ) },
                                         .mTint = {} } );
        return entity;
    }

    // White ground under an even sky, a wall across it whose face is at
    // z = 0, the eye above looking down at the ground before it.
    Scene Level( f32 occlusion )
    {
        const string white = R"({ "params": { "base_color": [ 0.8, 0.8, 0.8, 1 ], "roughness": 1 } })";
        Scene scene;
        Add( scene, "ground", MakePlane( 40.0f ), vec3( 0.0f ), white );
        Add( scene, "wall", MakeBox( vec3( 40.0f, 2.0f, 1.0f ) ), vec3( 0.0f, 1.0f, -0.5f ), white );
        const Color grey{ .mR = 0.7f, .mG = 0.7f, .mB = 0.7f, .mA = 1.0f };
        const Entity sky = CreateChild( scene, scene.Root(), Make( "sky" ) );
        scene.Add<Sky>( sky, Sky{ .mZenith = grey, .mHorizon = grey, .mGround = grey } );
        scene.Add<PostProcess>( sky, PostProcess{ .mBloom = 0.0f, .mAmbientOcclusion = occlusion } );
        const Entity eye = CreateChild( scene, scene.Root(), Make( "eye" ) );
        scene.Add<Transform>(
            eye, Transform{ .mPosition = { 0.0f, 6.0f, 2.0f }, .mRotation = { glm::radians( -90.0f ), 0.0f, 0.0f } } );
        scene.Add<Camera>( eye );
        return scene;
    }

    // How bright the ground is `z` meters from the wall, along a row of it.
    static f32 GroundAt( const vector<u8>& pixels, f32 z )
    {
        const f32 pixelsPerMeter = static_cast<f32>( cSize ) * 0.5f / ( 6.0f * tan( glm::radians( 30.0f ) ) );
        const i32 y = static_cast<i32>( static_cast<f32>( cSize ) * 0.5f + ( z - 2.0f ) * pixelsPerMeter );
        f32 sum = 0.0f;
        for ( i32 x = 32; x < 96; ++x )
            sum += test::ColorAt( pixels, cSize, x, y ).g;
        return sum / 64.0f;
    }
};
}

TEST_CASE( "The ground by a wall is darker the nearer it is, and the open ground stays as it was" )
{
    Yard yard;
    World plain( yard.mApp, yard.Level( 0.0f ) );
    const vector<u8> without = yard.Draw( plain );
    World shaded( yard.mApp, yard.Level( 1.0f ) );
    const vector<u8> with = yard.Draw( shaded );
    World dark( yard.mApp, yard.Level( 3.0f ) );
    const vector<u8> darker = yard.Draw( dark );

    CHECK( Yard::GroundAt( without, 0.1f ) == doctest::Approx( Yard::GroundAt( without, 3.0f ) ).epsilon( 0.02 ) );
    CHECK( Yard::GroundAt( with, 0.1f ) < Yard::GroundAt( without, 0.1f ) * 0.92f );
    CHECK( Yard::GroundAt( with, 0.1f ) < Yard::GroundAt( with, 0.4f ) - 0.01f );
    CHECK( Yard::GroundAt( darker, 0.1f ) < Yard::GroundAt( with, 0.1f ) - 0.05f );
    // Farther than the radius: a flat surface does not shade itself.
    for ( const f32 z : { 1.5f, 2.5f, 4.0f } )
    {
        CAPTURE( z );
        CHECK( Yard::GroundAt( with, z ) == doctest::Approx( Yard::GroundAt( without, z ) ).epsilon( 0.01 ) );
        CHECK( Yard::GroundAt( darker, z ) == doctest::Approx( Yard::GroundAt( without, z ) ).epsilon( 0.02 ) );
    }

    // The options turn it off whatever the level says, from frame to frame.
    RendererOptions options = yard.mRenderer.Options();
    options.mAmbientOcclusion = false;
    yard.mRenderer.SetOptions( options );
    CHECK( yard.Draw( shaded ) == without );
    options.mAmbientOcclusion = true;
    yard.mRenderer.SetOptions( options );
    CHECK( yard.Draw( shaded ) == with );
}

TEST_CASE( "The shade is the same in a view drawn at another share of its size" )
{
    Yard yard;
    World world( yard.mApp, yard.Level( 2.0f ) );
    const vector<u8> whole = yard.Draw( world );
    for ( const f32 scale : { 0.75f, 1.5f } )
    {
        CAPTURE( scale );
        yard.mView.SetScale( scale );
        const vector<u8> scaled = yard.Draw( world );
        for ( const f32 z : { 0.2f, 0.4f, 1.0f, 3.0f } )
        {
            CAPTURE( z );
            CHECK( Yard::GroundAt( scaled, z ) == doctest::Approx( Yard::GroundAt( whole, z ) ).epsilon( 0.04 ) );
        }
    }
}

TEST_CASE( "Glass over a dark corner is not darkened itself, and shades nothing" )
{
    Yard yard;
    const auto drawn = [&]( f32 occlusion, bool glass ) {
        Scene scene = yard.Level( occlusion );
        if ( glass )
            yard.Add( scene, "glass", MakeBox( vec3( 40.0f, 0.02f, 3.0f ) ), vec3( 0.0f, 0.3f, 2.0f ),
                      R"({ "transparent": true, "params": { "base_color": [ 1, 1, 1, 0.999 ], "roughness": 1 } })" );
        World world( yard.mApp, std::move( scene ) );
        return yard.Draw( world );
    };
    // All but opaque, half a meter from the wall and on: its own color.
    CHECK( Yard::GroundAt( drawn( 3.0f, true ), 1.0f ) ==
           doctest::Approx( Yard::GroundAt( drawn( 0.0f, true ), 1.0f ) ).epsilon( 0.01 ) );
    // The ground beyond its edge, near enough to be shaded by a solid one.
    CHECK( Yard::GroundAt( drawn( 3.0f, true ), 3.7f ) ==
           doctest::Approx( Yard::GroundAt( drawn( 3.0f, false ), 3.7f ) ).epsilon( 0.01 ) );
}
#endif
