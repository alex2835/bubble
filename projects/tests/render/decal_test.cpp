// Decals: a material laid over the surfaces in a box, and over nothing
// else. Not on the web, as gpu_test.cpp.
#ifndef __EMSCRIPTEN__
#include "bubble/assets/texture_asset.hpp"
#include "render/render_fixture.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr i32 cSize = 96;
constexpr vec3 cDown( -1.5707963f, 0.0f, 0.0f );

// A grey ground under an even sky, the eye 6 meters over its middle looking
// straight down: X is right, -Z up the picture, 13.9 pixels a meter.
struct Ground : RenderFixture
{
    Scene mScene;

    Ground() : RenderFixture( cSize )
    {
        const Color white{ .mR = 1.0f, .mG = 1.0f, .mB = 1.0f, .mA = 1.0f };
        mScene.Add<Sky>( Child( "sky" ), Sky{ .mZenith = white, .mHorizon = white, .mGround = white } );
        const Entity eye = Child( "eye" );
        mScene.Add<Transform>( eye, Transform{ .mPosition = { 0.0f, 6.0f, 0.0f }, .mRotation = cDown } );
        mScene.Add<Camera>( eye );
        AddModel( "ground", MakePlane( 20.0f ), vec3( 0.0f ), Grey() );
    }

    Entity Child( string_view name ) { return CreateChild( mScene, mScene.Root(), Make( name ) ); }

    AssetId Grey() { return Colored( "grey", "0.5, 0.5, 0.5, 1" ); }

    AssetId Colored( string_view name, string_view color, string_view more = "" )
    {
        return ImportMaterial(
            format( "materials/{}.mat", name ),
            format( R"({{ {} "params": {{ "base_color": [ {} ], "roughness": 1 }} }})", more, color ) );
    }

    Entity AddModel( string_view name, const ModelAsset& model, vec3 position, AssetId material )
    {
        const Entity entity = Child( name );
        mScene.Add<Transform>( entity, Transform{ .mPosition = position } );
        mScene.Add<Model>( entity, Model{ .mAsset = ImportModel( format( "models/{}.glb", name ), model ),
                                          .mMaterials = { material },
                                          .mTint = {} } );
        return entity;
    }

    Entity AddDecal( string_view name, const Decal& decal, vec3 position = vec3( 0.0f ) )
    {
        const Entity entity = Child( name );
        mScene.Add<Transform>( entity, Transform{ .mPosition = position, .mRotation = cDown } );
        mScene.Add<Decal>( entity, decal );
        return entity;
    }

    // The color at a point of the ground.
    static vec3 At( const vector<u8>& pixels, f32 x, f32 z )
    {
        const f32 perMeter = static_cast<f32>( cSize ) * 0.5f / ( 6.0f * tan( glm::radians( 30.0f ) ) );
        const f32 middle = static_cast<f32>( cSize ) * 0.5f;
        return test::ColorAt( pixels, cSize, static_cast<i32>( middle + x * perMeter ),
                              static_cast<i32>( middle + z * perMeter ) );
    }
};

bool Same( vec3 a, vec3 b )
{
    return glm::length( a - b ) < 0.02f;
}

bool Red( vec3 color )
{
    return color.r > color.g * 1.8f and color.r > color.b * 1.8f;
}

bool Green( vec3 color )
{
    return color.g > color.r * 1.8f and color.g > color.b * 1.8f;
}

bool Blue( vec3 color )
{
    return color.b > color.r * 1.8f and color.b > color.g * 1.8f;
}
}

TEST_CASE( "A decal lays its material over the ground in its box, its image upright to one who looks its way" )
{
    Ground f;
    // Red, green over blue, and nothing.
    const AssetId image = f.Import(
        "images/corners.png",
        WriteTextureAsset( TextureAsset{ .mSrgb = true,
                                         .mMips = { TextureMip{ .mWidth = 2,
                                                                .mHeight = 2,
                                                                .mPixels = { 255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255,
                                                                             255, 255, 255, 255, 0 } } } } ),
        cTextureKind );
    const AssetId sign = f.ImportMaterial(
        "materials/sign.mat",
        format( R"({{ "params": {{ "base_color_map": {{ "asset": "{}" }}, "roughness": 1 }} }})", image.ToString() ) );
    f.AddDecal( "sign", Decal{ .mMaterial = sign, .mSize = { 3.0f, 2.0f, 0.5f }, .mTint = {} } );
    World world( f.mApp, std::move( f.mScene ) );
    const vector<u8> pixels = f.Draw( world );
    const vec3 ground = Ground::At( pixels, -2.5f, 2.5f );
    CHECK( Red( Ground::At( pixels, -1.2f, -0.8f ) ) );
    CHECK( Green( Ground::At( pixels, 1.2f, -0.8f ) ) );
    CHECK( Blue( Ground::At( pixels, -1.2f, 0.8f ) ) );
    // Its transparent part, and past its edges.
    CHECK( Same( Ground::At( pixels, 1.3f, 0.9f ), ground ) );
    CHECK( Same( Ground::At( pixels, -1.8f, -0.8f ), ground ) );
    CHECK( Same( Ground::At( pixels, -1.2f, -1.3f ), ground ) );
    CHECK( f.mView.Stats().mDecalDrawCalls == 1 );
}

TEST_CASE( "A material with depth is seen into from the side: past a hole's near edge, not through it" )
{
    // Red as high as the ground, then a hole: a green strip, and blue.
    TextureMip colors{ .mWidth = 32, .mHeight = 4, .mPixels = {} };
    TextureMip heights{ .mWidth = 32, .mHeight = 4, .mPixels = {} };
    for ( u32 texel = 0; texel < 32 * 4; ++texel )
    {
        const u32 across = texel % 32;
        const array<u8, 4> color = across < 16   ? array<u8, 4>{ 255, 0, 0, 255 }
                                   : across < 20 ? array<u8, 4>{ 0, 255, 0, 255 }
                                                 : array<u8, 4>{ 0, 0, 255, 255 };
        const u8 height = across < 16 ? 255 : 0;
        colors.mPixels.insert( colors.mPixels.end(), color.begin(), color.end() );
        for ( const u8 channel : { height, height, height, u8( 255 ) } )
            heights.mPixels.push_back( channel );
    }
    const auto drawn = [&]( f32 depth, f32 x ) {
        Ground f;
        const AssetId color = f.Import(
            "images/hole.png", WriteTextureAsset( TextureAsset{ .mSrgb = true, .mMips = { colors } } ), cTextureKind );
        const AssetId height =
            f.Import( "images/hole_height.png",
                      WriteTextureAsset( TextureAsset{ .mSrgb = false, .mMips = { heights } } ), cTextureKind );
        const AssetId hole = f.ImportMaterial(
            "materials/hole.mat",
            format( R"({{ "params": {{ "base_color_map": {{ "asset": "{}" }}, "height_map": {{ "asset": "{}" }},
                         "depth": {}, "roughness": 1 }} }})",
                    color.ToString(), height.ToString(), depth ) );
        f.AddDecal( "hole", Decal{ .mMaterial = hole, .mSize = { 2.0f, 2.0f, 0.5f }, .mTint = {} },
                    vec3( x, 0.0f, 0.0f ) );
        World world( f.mApp, std::move( f.mScene ) );
        return f.Draw( world );
    };
    // The eye is six meters over the ground, two aside: looking down a hole of
    // 0.9 - 0.45 of the image's width - its ray goes 0.3 on. On the right, away from the near edge.
    const vector<u8> flat = drawn( 0.0f, 2.0f );
    CHECK( Red( Ground::At( flat, 1.8f, 0.0f ) ) );
    CHECK( Green( Ground::At( flat, 2.12f, 0.0f ) ) );
    const vector<u8> right = drawn( 0.45f, 2.0f );
    CHECK( Red( Ground::At( right, 1.8f, 0.0f ) ) );
    CHECK( Blue( Ground::At( right, 2.12f, 0.0f ) ) );
    // On the left the bottom comes nearer, the far wall in sight.
    const vector<u8> left = drawn( 0.45f, -2.0f );
    CHECK( Red( Ground::At( left, -2.2f, 0.0f ) ) );
    CHECK( Green( Ground::At( left, -1.62f, 0.0f ) ) );
    CHECK( Blue( Ground::At( drawn( 0.0f, -2.0f ), -1.62f, 0.0f ) ) );
}

TEST_CASE( "A decal lies on opaque models that take it, within its depth and turned to it" )
{
    Ground f;
    const AssetId red = f.Colored( "red", "1, 0, 0, 1" );
    const AssetId grey = f.Grey();
    const ModelAsset crate = MakeBox( vec3( 1.0f ) );
    // Half sunk, their tops 20 cm over the ground, but for the tall one.
    f.AddModel( "takes", crate, vec3( -2.0f, -0.3f, 0.0f ), grey );
    const Entity refuses = f.AddModel( "refuses", crate, vec3( 0.0f, -0.3f, 0.0f ), grey );
    f.AddModel( "tall", crate, vec3( 2.0f, 1.0f, 0.0f ), grey );
    f.AddModel( "glass", crate, vec3( 0.0f, -0.3f, 2.0f ),
                f.Colored( "glass", "0.5, 0.5, 0.5, 0.99", R"("transparent": true,)" ) );
    const Entity decal = f.AddDecal( "paint", Decal{ .mMaterial = red, .mSize = { 7.0f, 7.0f, 1.0f }, .mTint = {} } );
    f.mScene.Get<Model>( refuses ).mTakesDecals = false;
    World world( f.mApp, std::move( f.mScene ) );
    const vector<u8> pixels = f.Draw( world );
    CHECK( Red( Ground::At( pixels, -1.0f, -1.5f ) ) );
    CHECK( Red( Ground::At( pixels, -2.0f, 0.0f ) ) );
    CHECK_FALSE( Red( Ground::At( pixels, 0.0f, 0.0f ) ) );
    CHECK_FALSE( Red( Ground::At( pixels, 2.5f, 0.0f ) ) );
    CHECK_FALSE( Red( Ground::At( pixels, 0.0f, 2.0f ) ) );

    // Laid from the side, the ground is turned from it by 90°.
    Scene& scene = world.GetScene();
    scene.Get<Transform>( decal ).mRotation = vec3( 0.0f );
    scene.Get<Decal>( decal ).mSize = vec3( 7.0f );
    CHECK_FALSE( Red( Ground::At( f.Draw( world ), -1.0f, -1.5f ) ) );
    scene.Get<Decal>( decal ).mAngle = glm::radians( 180.0f );
    CHECK( Red( Ground::At( f.Draw( world ), -1.0f, -1.5f ) ) );
}

TEST_CASE( "Of two decals the greater order lies over, and a tint's opacity fades one" )
{
    Ground f;
    const AssetId red = f.Colored( "red", "1, 0, 0, 1" );
    const AssetId blue = f.Colored( "blue", "0, 0, 1, 1" );
    const vec3 size( 2.0f, 2.0f, 0.5f );
    const Entity first = f.AddDecal( "first", Decal{ .mMaterial = red, .mSize = size, .mTint = {}, .mOrder = 1 } );
    f.AddDecal( "second", Decal{ .mMaterial = blue, .mSize = size, .mTint = {} } );
    World world( f.mApp, std::move( f.mScene ) );
    Scene& scene = world.GetScene();
    CHECK( Red( Ground::At( f.Draw( world ), 0.0f, 0.0f ) ) );
    scene.Get<Decal>( first ).mOrder = -1;
    CHECK( Blue( Ground::At( f.Draw( world ), 0.0f, 0.0f ) ) );

    scene.Get<Decal>( first ).mOrder = 1;
    scene.Get<Decal>( first ).mTint.mA = 0.5f;
    const vec3 both = Ground::At( f.Draw( world ), 0.0f, 0.0f );
    CHECK( both.r == doctest::Approx( both.b ).epsilon( 0.1 ) );
    CHECK( both.g < both.r * 0.5f );
    scene.Get<Decal>( first ).mTint.mA = 0.0f;
    CHECK( Blue( Ground::At( f.Draw( world ), 0.0f, 0.0f ) ) );
}

TEST_CASE( "A decal's three numbers of its own are its material's in.custom, and 0 unless it has any" )
{
    Ground f;
    // Light of its own, whatever falls on it: of each number a color.
    const AssetId shader = f.Import( "shaders/numbers.wgsl", R"(
fn surface( in: SurfaceInput ) -> SurfaceOutput
{
    var out = surface_defaults( in );
    out.albedo = vec3f( 0.0 );
    out.emissive = in.custom * 0.6;
    return out;
}
)",
                                     cShaderKind );
    const AssetId numbers = f.ImportMaterial( "materials/numbers.mat",
                                              format( R"({{ "shader": {{ "asset": "{}" }} }})", shader.ToString() ) );
    const auto lay = [&]( string_view name, f32 x, vec3 custom ) {
        return f.AddDecal( name, Decal{ .mMaterial = numbers, .mTint = {}, .mCustom = custom }, { x, 0.0f, 0.0f } );
    };
    const Entity changing = lay( "red", -1.5f, { 1.0f, 0.0f, 0.0f } );
    lay( "blue", 0.0f, { 0.0f, 0.0f, 1.0f } );
    lay( "none", 1.5f, vec3( 0.0f ) );
    World world( f.mApp, std::move( f.mScene ) );
    const vector<u8> pixels = f.Draw( world );
    CHECK( Red( Ground::At( pixels, -1.5f, 0.0f ) ) );
    CHECK( Blue( Ground::At( pixels, 0.0f, 0.0f ) ) );
    // Black, but for the sky in it.
    CHECK( glm::length( Ground::At( pixels, 1.5f, 0.0f ) ) < 0.3f );
    // As it lies they change, and no more than that one's.
    world.GetScene().Get<Decal>( changing ).mCustom = { 0.0f, 1.0f, 0.0f };
    const vector<u8> later = f.Draw( world, 1 );
    CHECK( Green( Ground::At( later, -1.5f, 0.0f ) ) );
    CHECK( Blue( Ground::At( later, 0.0f, 0.0f ) ) );
}

TEST_CASE( "A normal map leans a surface as its image says: red along it, green up it" )
{
    Ground f;
    // Green where it leans as asked. On the ground the image goes along X, and up it is away along -Z.
    const AssetId shader = f.Import( "shaders/leans.wgsl", R"(
fn surface( in: SurfaceInput ) -> SurfaceOutput
{
    var out = surface_defaults( in );
    let leans = perturb_normal( in, normalize( vec3f( in.custom.xy, 1.0 ) ) );
    let asked = normalize( vec3f( in.custom.x, 1.0, -in.custom.y ) );
    out.albedo = vec3f( 0.0 );
    out.emissive = select( vec3f( 0.6, 0.0, 0.0 ), vec3f( 0.0, 0.6, 0.0 ), dot( leans, asked ) > 0.99 );
    return out;
}
)",
                                     cShaderKind );
    const AssetId leans = f.ImportMaterial( "materials/leans.mat",
                                            format( R"({{ "shader": {{ "asset": "{}" }} }})", shader.ToString() ) );
    const array<vec3, 4> ways{ vec3( 1.0f, 0.0f, 0.0f ), vec3( -1.0f, 0.0f, 0.0f ), vec3( 0.0f, 1.0f, 0.0f ),
                               vec3( 0.0f, -1.0f, 0.0f ) };
    for ( size_t way = 0; way < ways.size(); ++way )
        f.AddDecal( format( "way_{}", way ), Decal{ .mMaterial = leans, .mTint = {}, .mCustom = ways[way] },
                    { -2.25f + 1.5f * static_cast<f32>( way ), 0.0f, 0.0f } );
    World world( f.mApp, std::move( f.mScene ) );
    const vector<u8> pixels = f.Draw( world );
    for ( size_t way = 0; way < ways.size(); ++way )
    {
        CAPTURE( way );
        CHECK( Green( Ground::At( pixels, -2.25f + 1.5f * static_cast<f32>( way ), 0.0f ) ) );
    }
}

TEST_CASE( "A decal is waited for as a mesh is, takes another material, and out of view costs nothing" )
{
    Ground f;
    const AssetId red = f.Colored( "red", "1, 0, 0, 1" );
    const AssetId blue = f.Colored( "blue", "0, 0, 1, 1" );
    const Entity decal = f.AddDecal( "paint", Decal{ .mMaterial = red, .mSize = { 2.0f, 2.0f, 0.5f }, .mTint = {} } );
    f.AddDecal( "empty", Decal{} );
    World world( f.mApp, std::move( f.mScene ) );
    CHECK( Red( Ground::At( f.Draw( world ), 0.0f, 0.0f ) ) );
    CHECK( f.mView.Stats().mLoading == 0 );
    CHECK( f.mView.Stats().mDecalDrawCalls == 1 );

    Scene& scene = world.GetScene();
    const ComponentTypes& types = f.mApp.GetComponentTypes();
    REQUIRE( types.TrySetField( scene, decal, *types.TryFind( "decal"_n ), *FieldPath::TryParse( "material" ),
                                MetaAny( blue ) ) );
    CHECK( Blue( Ground::At( f.Draw( world ), 0.0f, 0.0f ) ) );
    scene.Get<Transform>( decal ).mPosition.x = 50.0f;
    const vec3 bare = Ground::At( f.Draw( world ), 0.0f, 0.0f );
    CHECK_FALSE( Blue( bare ) );
    CHECK( f.mView.Stats().mDecalDrawCalls == 0 );
    // Around the eye: all of the picture may be its.
    scene.Get<Transform>( decal ).mPosition.x = 0.0f;
    scene.Get<Decal>( decal ).mSize = vec3( 3.0f, 3.0f, 20.0f );
    CHECK( Blue( Ground::At( f.Draw( world ), 0.0f, 0.0f ) ) );
    CHECK( Same( Ground::At( f.Draw( world ), 2.5f, 0.0f ), bare ) );
}
#endif
