// A ray on a model as it is drawn: a still one placed and scaled, a skinned
// one bent by its pose - the joint it struck, and the place in the joint's
// space -, and a script asking it of an entity.
#include "bubble/assets/model_primitives.hpp"
#include "bubble/render/model_ray.hpp"
#include "physics/physics_fixture.hpp"

using namespace bubble;
using namespace bubble::test;

namespace
{
// A strip 0.6 wide and 2 high, seen from both sides, on two joints: "lower"
// at the origin, "upper" one up from it; each half on its own, a row a
// little over the middle taking to both.
ModelAsset Strip()
{
    ModelMesh mesh{ .mMaterial = "skin", .mVertices = {}, .mLods = {} };
    for ( const f32 y : { 0.0f, 0.9f, 1.1f, 2.0f } )
        for ( const f32 x : { -0.3f, 0.3f } )
        {
            mesh.mVertices.push_back(
                ModelVertex{ .mPosition = vec3( x, y, 0.0f ), .mNormal = vec3( 0, 0, 1 ), .mUv = vec2( 0.0f ) } );
            const u16 joint = y > 1.0f ? 1 : 0;
            mesh.mSkin.push_back( ModelSkinVertex{ .mJoints = { joint, 0, 0, 0 }, .mWeights = vec4( 1, 0, 0, 0 ) } );
        }
    mesh.mLods.push_back(
        ModelLod{ .mError = 0, .mIndices = { 0, 1, 3, 0, 3, 2, 2, 3, 5, 2, 5, 4, 4, 5, 7, 4, 7, 6 } } );
    ModelAsset model{ .mMin = vec3( -0.3f, 0.0f, 0.0f ), .mMax = vec3( 0.3f, 2.0f, 0.0f ), .mMeshes = { mesh } };
    model.mJoints = { ModelJoint{ .mName = "lower" },
                      ModelJoint{ .mName = "upper",
                                  .mRest = glm::translate( mat4( 1.0f ), vec3( 0.0f, 1.0f, 0.0f ) ),
                                  .mInverseBind = glm::translate( mat4( 1.0f ), vec3( 0.0f, -1.0f, 0.0f ) ),
                                  .mParent = 0 } };
    return model;
}

bool Near( vec3 a, vec3 b )
{
    return glm::distance( a, b ) < 1e-3f;
}
}

TEST_CASE( "A ray on a model meets its nearest triangle, placed, turned and scaled as the model is" )
{
    const ModelAsset box = MakeBox( vec3( 1.0f ) );
    // Two wide along the world's X, its middle ten meters off.
    const mat4 world = glm::translate( mat4( 1.0f ), vec3( 0, 0, -10 ) ) *
                       glm::rotate( mat4( 1.0f ), glm::radians( 90.0f ), vec3( 0, 1, 0 ) ) *
                       glm::scale( mat4( 1.0f ), vec3( 1, 1, 2 ) );
    const auto hitMaybe = TryHitModel( box, {}, world, vec3( 0.9f, 0.2f, 0 ), vec3( 0.9f, 0.2f, -40 ) );
    REQUIRE( hitMaybe );
    CHECK( Near( hitMaybe->mPoint, vec3( 0.9f, 0.2f, -9.5f ) ) );
    CHECK( Near( hitMaybe->mNormal, vec3( 0, 0, 1 ) ) );
    CHECK( hitMaybe->mDistance == doctest::Approx( 9.5f ) );
    CHECK_FALSE( hitMaybe->mJointMaybe );
    // Past its side, and short of it.
    CHECK_FALSE( TryHitModel( box, {}, world, vec3( 1.1f, 0.2f, 0 ), vec3( 1.1f, 0.2f, -40 ) ) );
    CHECK_FALSE( TryHitModel( box, {}, world, vec3( 0.9f, 0.2f, 0 ), vec3( 0.9f, 0.2f, -9 ) ) );
}

TEST_CASE( "A ray on a skinned model meets it as it is bent, and says which joint, and where on it" )
{
    const ModelAsset strip = Strip();
    const mat4 world = glm::translate( mat4( 1.0f ), vec3( 5, 0, 0 ) );
    // At rest with no pose: the upper half, from in front.
    const auto restMaybe = TryHitModel( strip, {}, world, vec3( 5.1f, 1.7f, 3 ), vec3( 5.1f, 1.7f, -3 ) );
    REQUIRE( restMaybe );
    CHECK( restMaybe->mJointMaybe == 1u );
    CHECK( Near( restMaybe->mOnJoint, vec3( 0.1f, 0.7f, 0 ) ) );
    CHECK( Near( restMaybe->mOnJointNormal, vec3( 0, 0, 1 ) ) );
    CHECK( TryHitModel( strip, {}, world, vec3( 5.1f, 0.5f, -3 ), vec3( 5.1f, 0.5f, 3 ) )->mJointMaybe == 0u );

    // Upper turned a quarter about Z: it points along -X.
    const mat4 bend = glm::translate( mat4( 1.0f ), vec3( 0, 1, 0 ) ) *
                      glm::rotate( mat4( 1.0f ), glm::radians( 90.0f ), vec3( 0, 0, 1 ) ) *
                      glm::translate( mat4( 1.0f ), vec3( 0, -1, 0 ) );
    const vector<mat4> pose{ mat4( 1.0f ), bend };
    CHECK_FALSE( TryHitModel( strip, pose, world, vec3( 5.1f, 1.7f, 3 ), vec3( 5.1f, 1.7f, -3 ) ) );
    const auto bentMaybe = TryHitModel( strip, pose, world, vec3( 4.3f, 1.1f, 3 ), vec3( 4.3f, 1.1f, -3 ) );
    REQUIRE( bentMaybe );
    CHECK( bentMaybe->mJointMaybe == 1u );
    CHECK( Near( bentMaybe->mPoint, vec3( 4.3f, 1.1f, 0 ) ) );
    CHECK( Near( bentMaybe->mOnJoint, vec3( 0.1f, 0.7f, 0 ) ) );
}

TEST_CASE( "A script asks a ray of an entity's model: the bone by its name, nothing for a miss" )
{
    PhysicsFixture f;
    const AssetId script = f.AddScript( "scripts/shoots.luau", R"(
type Self = { entity: entity }
local function said( hit: { bone: string?, point: vector, distance: number }? ): string
    return if hit then string.format( "%s %.1f %.1f", hit.bone or "no bone", hit.point.y, hit.distance ) else "missed"
end
function on_update( self: Self, dt: number )
    local model = self.entity.model
    record( said( model:raycast( vector.create( 0, 1.5, 2 ), vector.create( 0, 1.5, -2 ) ) ) )
    record( said( model:raycast( vector.create( 1, 1.5, 2 ), vector.create( 1, 1.5, -2 ) ) ) )
end
)" );
    Scene scene;
    const Entity strip = PhysicsFixture::Place( scene, "strip", Transform{} );
    scene.Add<Model>( strip,
                      Model{ .mAsset = f.AddModel( "models/strip.glb", Strip() ), .mMaterials = {}, .mTint = {} } );
    scene.Add<Script>( strip, Script{ .mAsset = script, .mProps = Value( Value::Record{} ) } );
    World world( f.mApp, std::move( scene ) );
    // Its first frame has nothing drawn yet to shoot at.
    for ( int frame = 0; frame < 4; ++frame )
    {
        f.mApp.GetJobs().RunMainQueue();
        world.Frame( 1.0 / 60.0 );
    }
    REQUIRE( f.mRecorded.size() >= 4 );
    CHECK( f.mRecorded[f.mRecorded.size() - 2] == "upper 1.5 2.0" );
    CHECK( f.mRecorded.back() == "missed" );
}
