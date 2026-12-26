// A skinned model drawn: at rest with no pose, bent by the pose the
// animation module writes - surfaces, shadow and picking each through their
// skinned pipelines. Not on the web, as gpu_test.cpp.
#ifndef __EMSCRIPTEN__
#include "bubble/animation/animation.hpp"
#include "render/render_fixture.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr i32 cSize = 128;

// A strip 0.6 wide and 2 high on three joints - a root, "lower" at the
// origin, "upper" one up -: its bottom row on lower, its middle half on
// each, its top on upper.
ModelAsset Strip()
{
    ModelMesh mesh{ .mMaterial = "skin", .mVertices = {}, .mLods = {} };
    for ( const f32 y : { 0.0f, 1.0f, 2.0f } )
        for ( const f32 x : { -0.3f, 0.3f } )
        {
            mesh.mVertices.push_back(
                ModelVertex{ .mPosition = vec3( x, y, 0.0f ), .mNormal = vec3( 0, 0, 1 ), .mUv = vec2( 0.0f ) } );
            const f32 onUpper = y / 2.0f;
            mesh.mSkin.push_back(
                ModelSkinVertex{ .mJoints = { 1, 2, 0, 0 }, .mWeights = vec4( 1.0f - onUpper, onUpper, 0.0f, 0.0f ) } );
        }
    mesh.mLods.push_back( ModelLod{ .mError = 0, .mIndices = { 0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4 } } );
    ModelAsset model{ .mMin = vec3( -0.3f, 0.0f, 0.0f ), .mMax = vec3( 0.3f, 2.0f, 0.0f ), .mMeshes = { mesh } };
    model.mJoints = { ModelJoint{ .mName = "root" }, ModelJoint{ .mName = "lower" },
                      ModelJoint{ .mName = "upper",
                                  .mRest = glm::translate( mat4( 1.0f ), vec3( 0.0f, 1.0f, 0.0f ) ),
                                  .mInverseBind = glm::translate( mat4( 1.0f ), vec3( 0.0f, -1.0f, 0.0f ) ) } };
    return model;
}

bool Covered( const vector<u8>& pixels, i32 x, i32 y )
{
    return glm::length( ColorAt( pixels, cSize, x, y ) - ColorAt( pixels, cSize, 0, 0 ) ) > 0.1f;
}
}

TEST_CASE( "A skinned model is drawn at rest with no pose, and bent as its pose has it" )
{
    RenderFixture f( cSize );
    Scene scene;
    const Entity strip = CreateChild( scene, scene.Root(), Make( "strip" ) );
    scene.Add<Transform>( strip );
    scene.Add<Model>( strip,
                      Model{ .mAsset = f.ImportModel( "models/strip.glb", Strip() ), .mMaterials = {}, .mTint = {} } );
    const Entity camera = CreateChild( scene, scene.Root(), Make( "camera" ) );
    scene.Add<Transform>( camera, Transform{ .mPosition = { 0.0f, 1.0f, 4.0f } } );
    scene.Add<Camera>( camera );
    const Entity sun = CreateChild( scene, scene.Root(), Make( "sun" ) );
    scene.Add<Transform>( sun, Transform{ .mRotation = { glm::radians( -20.0f ), glm::radians( 10.0f ), 0.0f } } );
    scene.Add<DirectionalLight>( sun );
    World world( f.mApp, std::move( scene ) );

    // Seen from 4 away: the strip's top half at (64, 42), and to its left,
    // where a bent top would go, (47, 60).
    const vector<u8> rest = f.Draw( world );
    CHECK( Covered( rest, 64, 42 ) );
    CHECK_FALSE( Covered( rest, 47, 60 ) );

    // Upper turned a quarter about Z: the top half points left.
    const mat4 bend = glm::translate( mat4( 1.0f ), vec3( 0.0f, 1.0f, 0.0f ) ) *
                      glm::mat4_cast( glm::angleAxis( glm::radians( 90.0f ), vec3( 0, 0, 1 ) ) ) *
                      glm::translate( mat4( 1.0f ), vec3( 0.0f, -1.0f, 0.0f ) );
    world.GetScene().Add<SkinPose>( strip, SkinPose{ .mMatrices = { mat4( 1.0f ), mat4( 1.0f ), bend } } );
    const vector<u8> bent = f.Draw( world, 2 );
    CHECK_FALSE( Covered( bent, 64, 42 ) );
    CHECK( Covered( bent, 47, 60 ) );

    // A click on the bent part finds the strip.
    f.mView.Pick( ivec2( 47, 60 ) );
    f.Draw( world, 1 );
    opt<Entity> picked;
    for ( u32 poll = 0; poll < 200 and not picked; ++poll )
    {
        f.mGpu->Poll();
        picked = f.mView.TryPicked();
    }
    CHECK( picked == strip );

    // A pose for another skeleton - of another length - is not this one's:
    // at rest.
    world.GetScene().Get<SkinPose>( strip ).mMatrices.pop_back();
    const vector<u8> again = f.Draw( world, 2 );
    CHECK( Covered( again, 64, 42 ) );
    CHECK_FALSE( Covered( again, 47, 60 ) );
}

TEST_CASE( "A decal hung on a bone lies on that model's skin alone and bends with it" )
{
    RenderFixture f( cSize );
    Scene scene;
    const Color white{ .mR = 1.0f, .mG = 1.0f, .mB = 1.0f, .mA = 1.0f };
    scene.Add<Sky>( CreateChild( scene, scene.Root(), Make( "sky" ) ),
                    Sky{ .mZenith = white, .mHorizon = white, .mGround = white } );
    const auto colored = [&]( string_view name, string_view color ) {
        return f.ImportMaterial( format( "materials/{}.mat", name ),
                                 format( R"({{ "params": {{ "base_color": [ {} ], "roughness": 1 }} }})", color ) );
    };
    const AssetId grey = colored( "grey", "0.5, 0.5, 0.5, 1" );
    const AssetId red = colored( "red", "1, 0, 0, 1" );
    const Entity strip = CreateChild( scene, scene.Root(), Make( "strip" ) );
    scene.Add<Transform>( strip );
    scene.Add<Model>(
        strip, Model{ .mAsset = f.ImportModel( "models/strip.glb", Strip() ), .mMaterials = { grey }, .mTint = {} } );
    // Close behind it, in the decal's box too.
    const Entity wall = CreateChild( scene, scene.Root(), Make( "wall" ) );
    scene.Add<Transform>( wall, Transform{ .mPosition = { 0.0f, 1.0f, -0.6f } } );
    scene.Add<Model>( wall, Model{ .mAsset = f.ImportModel( "models/wall.glb", MakeBox( vec3( 6.0f, 6.0f, 1.0f ) ) ),
                                   .mMaterials = { grey },
                                   .mTint = {} } );
    const Entity camera = CreateChild( scene, scene.Root(), Make( "camera" ) );
    scene.Add<Transform>( camera, Transform{ .mPosition = { 0.0f, 1.0f, 4.0f } } );
    scene.Add<Camera>( camera );
    // Around the middle of the top half, wider than it.
    const Entity stain = CreateChild( scene, strip, Make( "stain" ) );
    scene.Add<Transform>( stain, Transform{ .mPosition = { 0.0f, 0.6f, 0.0f } } );
    scene.Add<Decal>( stain, Decal{ .mMaterial = red, .mSize = { 1.2f, 0.5f, 0.8f }, .mTint = {} } );
    scene.Add<BoneAttachment>( stain, BoneAttachment{ .mBone = "upper" } );
    World world( f.mApp, std::move( scene ) );

    const auto red_ = []( const vector<u8>& pixels, i32 x, i32 y ) {
        const vec3 color = ColorAt( pixels, cSize, x, y );
        return color.r > color.g * 1.8f;
    };
    // At rest, with no animator: 1.6 up is at (64, 47).
    const vector<u8> rest = f.Draw( world );
    CHECK( red_( rest, 64, 47 ) );
    CHECK_FALSE( red_( rest, 64, 80 ) );
    // The wall behind has none, though the box reaches it.
    CHECK_FALSE( red_( rest, 78, 47 ) );
    CHECK( f.mView.Stats().mDecalDrawCalls == 1 );

    // The top half pointing left, it goes there with it.
    const mat4 bend = glm::translate( mat4( 1.0f ), vec3( 0.0f, 1.0f, 0.0f ) ) *
                      glm::mat4_cast( glm::angleAxis( glm::radians( 90.0f ), vec3( 0, 0, 1 ) ) ) *
                      glm::translate( mat4( 1.0f ), vec3( 0.0f, -1.0f, 0.0f ) );
    world.GetScene().Add<SkinPose>( strip, SkinPose{ .mMatrices = { mat4( 1.0f ), mat4( 1.0f ), bend } } );
    const vector<u8> bent = f.Draw( world, 2 );
    CHECK_FALSE( red_( bent, 64, 47 ) );
    CHECK( red_( bent, 47, 62 ) );

    // Not where the model takes none; nor off a bone it has not.
    world.GetScene().Get<Model>( strip ).mTakesDecals = false;
    f.Draw( world, 2 );
    CHECK( f.mView.Stats().mDecalDrawCalls == 0 );
}
#endif
