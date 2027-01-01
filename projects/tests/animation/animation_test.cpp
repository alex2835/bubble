// The animation module: a model's skeleton and clips, imported from one
// source, played by an animation graph - poses between steps, the skin the
// renderer draws, parameters and events through scripts, eased transitions,
// what hangs on joints, snapshots that play on the same.
#include "bubble/import/model_importer.hpp"
#ifdef BUBBLE_IMPORT_MODELS
#include "animation/skinned_model.hpp"
#include "bubble/animation/animation.hpp"
#include "bubble/animation/animation_assets.hpp"
#include "bubble/import/animation_graph_importer.hpp"
#include "bubble/import/import_cache.hpp"
#include "bubble/import/import_file.hpp"
#include "bubble/import/project_assets.hpp"
#include "bubble/import/script_importer.hpp"
#include "bubble/physics/physics.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/scene/engine_file.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scripts/script_declarations.hpp"
#include "bubble/scripts/script_module.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"
#include "log_watch.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
struct AnimationFixture
{
    // Before App: Jobs finishes the loads still waiting when it goes.
    hmap<string, string> mFiles;
    AssetCatalog mCatalog;
    App mApp{ AppOptions{ .mThreads = 1 } };
    AssetRegistry mAssets{ mCatalog, AssetRegistry::AtOnce( [this]( const AssetId& assetId, string_view kind ) {
                               const auto found = mFiles.find( ImportedPath( assetId, kind ).View() );
                               if ( found == mFiles.end() )
                                   return expected<string, string>( unexpected( "no such file"s ) );
                               return expected<string, string>( found->second );
                           } ),
                           mApp.GetJobs() };
    vector<string> mRecorded;

    // With the physics it comes before the animation, as the engine has them.
    explicit AnimationFixture( bool physics = false )
    {
        RegisterScriptLoader( mAssets );
        RegisterModelLoader( mAssets );
        RegisterAnimationLoaders( mAssets );
        mApp.AddModule( TransformModule() );
        mApp.AddModule( RenderModule( mAssets ) );
        mApp.AddModule(
            ScriptModule( mAssets, ScriptModuleOptions{ .mGlobals =
                                                            [this]( LuaState& lua, World& ) {
                                                                lua.Globals()["record"] = [this]( string text ) {
                                                                    mRecorded.push_back( std::move( text ) );
                                                                };
                                                            },
                                                        .mAliases = {},
                                                        .mTimeLimit = 1.0,
                                                        .mProgress = {},
                                                        .mSaves = {},
                                                        .mGameVersion = {} } ) );
        if ( physics )
            mApp.AddModule( PhysicsModule( mAssets ) );
        mApp.AddModule( AnimationModule( mAssets ) );
    }

    AssetId Import( string_view path, string source, const Importer& importer, string_view settings = "{}" )
    {
        mFiles[string( path )] = std::move( source );
        const AssetPath assetPath = *AssetPath::TryFrom( path );
        if ( not mCatalog.TryIdOf( assetPath ) )
            mCatalog.Add( AssetId::Generate(), assetPath );
        const AssetId assetId = *mCatalog.TryIdOf( assetPath );
        const auto importedMaybe = TryImportAsset( ProjectFiles::InMemory( mFiles ), importer, assetPath, assetId,
                                                   *Json::TryParse( settings ) );
        REQUIRE_MESSAGE( importedMaybe, importedMaybe.error() );
        return assetId;
    }

    AssetId ImportModel( string_view path, string source, string_view settings = "{}" )
    {
        for ( const Importer& importer : ModelImporters() )
            if ( AssetPath::TryFrom( path )->Extension() == importer.mExtension )
                return Import( path, std::move( source ), importer, settings );
        FAIL( "no importer for ", path );
        return {};
    }

    // What a model of these settings says when it does not import.
    string ErrorOfModel( string_view path, string source, string_view settings )
    {
        mFiles[string( path )] = std::move( source );
        const AssetPath assetPath = *AssetPath::TryFrom( path );
        for ( const Importer& importer : ModelImporters() )
            if ( assetPath.Extension() == importer.mExtension )
            {
                const auto importedMaybe = TryImportAsset( ProjectFiles::InMemory( mFiles ), importer, assetPath,
                                                           AssetId::Generate(), *Json::TryParse( settings ) );
                return importedMaybe ? string() : importedMaybe.error();
            }
        return "no importer";
    }

    AssetId Strip() { return ImportModel( "models/strip.glb", SkinnedGlb() ); }

    AssetId Graph( string_view path, string_view text )
    {
        return Import( path, string( text ), AnimationGraphImporter() );
    }

    AssetId Script( string_view path, string_view source )
    {
        return Import( path, string( source ), ScriptImporter() );
    }

    static Entity Place( Scene& scene, string_view name, Transform transform, Entity parent = Entity::Null )
    {
        const Entity entity =
            CreateChild( scene, parent == Entity::Null ? scene.Root() : parent, *Text::TryFrom( name ) );
        scene.Add<Transform>( entity, transform );
        return entity;
    }

    // An entity drawing `model`, animated by `graph`.
    static Entity Animated( Scene& scene,
                            AssetId model,
                            AssetId graph,
                            vec3 position = vec3( 0.0f ),
                            string_view name = "strip" )
    {
        const Entity entity = Place( scene, name, Transform{ .mPosition = position } );
        Model drawn;
        drawn.mAsset = model;
        scene.Add<Model>( entity, drawn );
        scene.Add<Animator>( entity, Animator{ .mGraph = graph, .mSpeed = 1 } );
        return entity;
    }

    // Frames with no time until what the world asked for has loaded: no
    // step is taken.
    void Settle( World& world )
    {
        for ( u32 turn = 0; turn < 4; ++turn )
        {
            mApp.GetJobs().RunMainQueue();
            world.Frame( 0.0 );
        }
    }

    // Steps, then a frame of no time: the pose of the step before the last.
    void Steps( World& world, u32 count )
    {
        for ( u32 step = 0; step < count; ++step )
        {
            mApp.GetJobs().RunMainQueue();
            world.Step();
        }
        world.Frame( 0.0 );
    }

    void Frames( World& world, u32 count )
    {
        for ( u32 frame = 0; frame < count; ++frame )
        {
            mApp.GetJobs().RunMainQueue();
            world.Frame( 1.0 / 60.0 );
        }
    }
};

// How far a matrix turns about Z.
f32 AngleZ( const mat4& matrix )
{
    return atan2( matrix[0][1], matrix[0][0] );
}

constexpr string_view cBend = R"({ "states": { "bend": { "clip": "bend" } } })";

constexpr string_view cBlend = R"({
  "parameters": { "mix": 0 },
  "states": { "mixed": { "blend": { "param": "mix", "points": [ ["bend", 0], ["lean", 1] ] } } } })";
}

TEST_CASE( "An animator plays its clip on its model's skeleton, the skin posed as the step before the last" )
{
    AnimationFixture f;
    const AssetId model = f.Strip();
    const AssetId graph = f.Graph( "anims/bend.anim", cBend );
    Scene scene;
    const Entity strip = AnimationFixture::Animated( scene, model, graph );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    AnimationWorld& animation = world.Get<AnimationWorld>();
    CHECK_FALSE( animation.TryState( strip ) );

    // 31 steps: the pose at 30 of 60 - halfway through bend's second.
    f.Steps( world, 31 );
    CHECK( animation.TryState( strip ) == "bend"s );
    const auto upperMaybe = animation.TryJoint( strip, "upper" );
    REQUIRE( upperMaybe );
    // Near enough: ozz keeps a clip's keys in 16 bits.
    CHECK( AngleZ( *upperMaybe ) == doctest::Approx( glm::radians( 45.0f ) ).epsilon( 0.005 ) );
    CHECK( glm::length( vec3( ( *upperMaybe )[3] ) - vec3( 0.0f, 1.0f, 0.0f ) ) < 1e-3f );
    CHECK_FALSE( animation.TryJoint( strip, "tail" ) );

    // The skin: each joint's pose times its inverse bind. The top turns
    // about upper.
    const SkinPose& skin = world.GetScene().Get<SkinPose>( strip );
    REQUIRE( skin.mMatrices.size() == 3 );
    const vec3 top = vec3( skin.mMatrices[2] * vec4( 0.1f, 2.0f, 0.0f, 1.0f ) );
    const vec3 expected =
        vec3( 0.0f, 1.0f, 0.0f ) + glm::angleAxis( glm::radians( 45.0f ), vec3( 0, 0, 1 ) ) * vec3( 0.1f, 1.0f, 0.0f );
    CHECK( glm::length( top - expected ) < 2e-3f );
    // As the renderer gets it.
    const RenderScene& render = world.Get<RenderScene>();
    REQUIRE( render.mItems.size() == 1 );
    REQUIRE( render.mItems[0].mSkinCount == 3 );
    CHECK( render.mSkins[render.mItems[0].mSkinFirst + 2] == skin.mMatrices[2] );

    // Its speed: 0 stands.
    world.GetScene().Get<Animator>( strip ).mSpeed = 0;
    f.Steps( world, 10 );
    CHECK( AngleZ( *animation.TryJoint( strip, "upper" ) ) ==
           doctest::Approx( glm::radians( 46.5f ) ).epsilon( 0.005 ) );

    // The pose before stays beside it, with the time between them: how it
    // goes. A frame that takes no time has no pose after another.
    world.GetScene().Get<Animator>( strip ).mSpeed = 1;
    world.Frame( 1.0 / 60 );
    world.Frame( 1.0 / 60 );
    const vector<mat4> shown = world.GetScene().Get<SkinPose>( strip ).mMatrices;
    world.Frame( 1.0 / 60 );
    world.Frame( 0.0 );
    const SkinPose& next = world.GetScene().Get<SkinPose>( strip );
    CHECK( ( next.mBefore == shown ) );
    CHECK( ( next.mMatrices != shown ) );
    CHECK( next.mSpan == doctest::Approx( 1.0f / 60 ).epsilon( 0.01 ) );
}

TEST_CASE( "A blend weighs its clips by a parameter a script sets, and a script hears the events passed" )
{
    AnimationFixture f;
    const AssetId model = f.Strip();
    const AssetId graph = f.Graph( "anims/mix.anim", R"({
      "parameters": { "mix": 0, "bent": false, "wave": "trigger" },
      "states": { "rest": {},
                  "mixed": { "blend": { "param": "mix", "points": [ ["bend", 0], ["lean", 1] ] } },
                  "lean": { "clip": "lean", "loop": false } },
      "transitions": [ { "from": "rest", "to": "mixed", "when": "bent", "duration": 0 },
                       { "from": "*", "to": "lean", "when": "wave", "duration": 0 },
                       { "from": "lean", "to": "return", "exit_time": 1, "duration": 0 } ],
      "events": { "bend": [ [0.45, "mid"] ], "lean": [ [0.25, "quarter"] ] } })" );
    const AssetId script = f.Script( "scripts/dancer.luau", R"(
function on_start( self )
    self.entity.animator:set( "bent", true )
    self.entity.animator:set( "mix", 0.4 )
end
function on_animation_event( self, name: string )
    record( name .. " " .. tostring( self.entity.animator.state ) )
end
)" );
    Scene scene;
    const Entity strip = AnimationFixture::Animated( scene, model, graph );
    scene.Add<Script>( strip, Script{ .mAsset = script } );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );

    f.Steps( world, 31 );
    AnimationWorld& animation = world.Get<AnimationWorld>();
    CHECK( animation.TryState( strip ) == "mixed"s );
    // Lower leans 0.4 of lean's turn, upper bends 0.6 of bend's: each clip
    // pins the joint the other turns at rest.
    const mat4 lower = *animation.TryJoint( strip, "lower" );
    const mat4 upper = *animation.TryJoint( strip, "upper" );
    const f32 phase = 29.0f / 60.0f;
    CHECK( AngleZ( lower ) == doctest::Approx( -glm::radians( 90.0f * phase ) * 0.4f ).epsilon( 0.02 ) );
    CHECK( AngleZ( glm::inverse( lower ) * upper ) ==
           doctest::Approx( glm::radians( 90.0f * phase ) * 0.6f ).epsilon( 0.02 ) );
    // Bend leads the blend: its event is heard.
    CHECK( f.mRecorded == vector<string>{ "mid mixed" } );

    // A trigger from outside: the one-shot plays to its end and returns.
    REQUIRE( animation.TryTrigger( strip, "wave" ) );
    f.Steps( world, 1 );
    CHECK( animation.TryState( strip ) == "lean"s );
    f.Steps( world, 65 );
    CHECK( animation.TryState( strip ) == "mixed"s );
    CHECK( f.mRecorded == vector<string>{ "mid mixed", "quarter lean" } );

    CHECK( animation.TrySet( strip, "nope", 1.0f ).error() == "no parameter nope (parameters: mix, bent, wave)" );
    CHECK( animation.TrySet( strip, "bent", 2.0f ).error() == "bent is true or false, not 2" );
    CHECK( animation.TrySet( strip, "mix", true ).error() == "mix is a number, not true" );
    CHECK( animation.TrySet( strip, "wave", true ).error() == "wave is a trigger: trigger it instead" );
    CHECK( animation.TryTrigger( strip, "bent" ).error() == "bent is not a trigger: set it instead" );
    CHECK( animation.TrySet( world.GetScene().Root(), "mix", 1.0f ).error() == "/ has no animator" );
}

TEST_CASE( "A transition eases the pose out of the state before rather than cutting to the new one" )
{
    AnimationFixture f;
    const AssetId model = f.Strip();
    const AssetId graph = f.Graph( "anims/relax.anim", R"({
      "parameters": { "relax": "trigger" },
      "states": { "bend": { "clip": "bend", "loop": false }, "rest": {} },
      "transitions": [ { "from": "bend", "to": "rest", "when": "relax", "duration": 0.5 } ] })" );
    Scene scene;
    const Entity strip = AnimationFixture::Animated( scene, model, graph );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    AnimationWorld& animation = world.Get<AnimationWorld>();
    // Bent all the way, and held there.
    f.Steps( world, 70 );
    CHECK( AngleZ( *animation.TryJoint( strip, "upper" ) ) ==
           doctest::Approx( glm::radians( 90.0f ) ).epsilon( 0.005 ) );

    REQUIRE( animation.TryTrigger( strip, "relax" ) );
    f.Steps( world, 1 );
    CHECK( animation.TryState( strip ) == "rest"s );
    // Where it was still, then on its way, then at rest.
    CHECK( AngleZ( *animation.TryJoint( strip, "upper" ) ) ==
           doctest::Approx( glm::radians( 90.0f ) ).epsilon( 0.005 ) );
    f.Frames( world, 12 );
    const f32 halfway = AngleZ( *animation.TryJoint( strip, "upper" ) );
    CHECK( halfway > glm::radians( 5.0f ) );
    CHECK( halfway < glm::radians( 85.0f ) );
    f.Frames( world, 30 );
    CHECK( abs( AngleZ( *animation.TryJoint( strip, "upper" ) ) ) < 1e-4f );
}

TEST_CASE(
    "A layer takes the joints of its mask as its clip has them in the model's space; its rest lets the body through" )
{
    AnimationFixture f;
    const AssetId model = f.Strip();
    const AssetId graph = f.Graph( "anims/layers.anim", R"({
      "parameters": { "wave": "trigger", "much": 1 },
      "states": { "leaning": { "clip": "lean", "loop": false } },
      "layers": { "top": { "mask": { "upper": 1 }, "weight": "much",
                           "states": { "none": {}, "waving": { "clip": "bend", "loop": false } },
                           "transitions": [ { "from": "none", "to": "waving", "when": "wave", "duration": 0 },
                                            { "from": "waving", "to": "none", "when": "wave", "duration": 0.2 } ] } } })" );
    Scene scene;
    const Entity strip = AnimationFixture::Animated( scene, model, graph );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    AnimationWorld& animation = world.Get<AnimationWorld>();
    const auto degrees = [&]( string_view joint ) {
        return glm::degrees( AngleZ( *animation.TryJoint( strip, joint ) ) );
    };
    f.Steps( world, 70 );
    CHECK( *animation.TryLayerState( strip, "top" ) == "none"s );
    CHECK( animation.TryLayerState( strip, "legs" ).error() == "no layer legs (layers: top)" );
    CHECK( degrees( "lower" ) == doctest::Approx( -90.0f ).epsilon( 0.01 ) );
    CHECK( degrees( "upper" ) == doctest::Approx( -90.0f ).epsilon( 0.01 ) );

    // Bent over, the lower still leans; the upper goes where its clip took it
    // from an upright lower.
    REQUIRE( animation.TryTrigger( strip, "wave" ) );
    f.Steps( world, 70 );
    CHECK( *animation.TryLayerState( strip, "top" ) == "waving"s );
    CHECK( degrees( "lower" ) == doctest::Approx( -90.0f ).epsilon( 0.01 ) );
    CHECK( degrees( "upper" ) == doctest::Approx( 90.0f ).epsilon( 0.01 ) );
    // Half of it, half way.
    REQUIRE( animation.TrySet( strip, "much", 0.5f ) );
    f.Steps( world, 1 );
    CHECK( abs( degrees( "upper" ) ) < 1.0f );
    REQUIRE( animation.TrySet( strip, "much", 1.0f ) );
    f.Steps( world, 1 );

    // Eased back to the body's.
    REQUIRE( animation.TryTrigger( strip, "wave" ) );
    f.Frames( world, 7 );
    const f32 halfway = degrees( "upper" );
    CHECK( halfway < 80.0f );
    CHECK( halfway > -80.0f );
    CHECK( degrees( "lower" ) == doctest::Approx( -90.0f ).epsilon( 0.01 ) );
    f.Frames( world, 20 );
    CHECK( degrees( "upper" ) == doctest::Approx( -90.0f ).epsilon( 0.01 ) );
}

TEST_CASE( "An additive layer lays on how far its clip went from its first frame; a mask's lost joint is said" )
{
    AnimationFixture f;
    LogWatch log;
    const AssetId model = f.Strip();
    const AssetId graph = f.Graph( "anims/add.anim", R"({
      "states": { "leaning": { "clip": "lean", "loop": false } },
      "layers": { "more": { "additive": true, "weight": 0.5, "states": { "bent": { "clip": "bend", "loop": false } } },
                  "tail": { "mask": { "Tail": 1 }, "states": { "bent": { "clip": "bend" } } } } })" );
    Scene scene;
    const Entity strip = AnimationFixture::Animated( scene, model, graph );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Steps( world, 70 );
    const AnimationWorld& animation = world.Get<AnimationWorld>();
    CHECK( glm::degrees( AngleZ( *animation.TryJoint( strip, "lower" ) ) ) ==
           doctest::Approx( -90.0f ).epsilon( 0.01 ) );
    CHECK( glm::degrees( AngleZ( *animation.TryJoint( strip, "upper" ) ) ) ==
           doctest::Approx( -45.0f ).epsilon( 0.01 ) );
    CHECK( log.Saw( LogLevel::Error, { "has no joint Tail for a layer's mask (joints: " } ) );
}

TEST_CASE( "A bone attachment hangs its entity on a joint of its parent's pose" )
{
    LogWatch log;
    AnimationFixture f;
    const AssetId model = f.Strip();
    const AssetId graph = f.Graph( "anims/bend.anim", cBend );
    Scene scene;
    const Entity strip = AnimationFixture::Animated( scene, model, graph, vec3( 2.0f, 0.0f, 0.0f ) );
    const Entity sword =
        AnimationFixture::Place( scene, "sword", Transform{ .mPosition = { 0.0f, 0.5f, 0.0f } }, strip );
    scene.Add<BoneAttachment>( sword, BoneAttachment{ .mBone = "upper" } );
    const Entity lost = AnimationFixture::Place( scene, "lost", Transform{ .mPosition = { 0.0f, 0.5f, 0.0f } }, strip );
    scene.Add<BoneAttachment>( lost, BoneAttachment{ .mBone = "tail" } );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Steps( world, 31 );

    const vec3 held = vec3( world.GetScene().Get<WorldTransform>( sword ).mMatrix[3] );
    const vec3 expected =
        vec3( 2.0f, 1.0f, 0.0f ) + glm::angleAxis( glm::radians( 45.0f ), vec3( 0, 0, 1 ) ) * vec3( 0.0f, 0.5f, 0.0f );
    CHECK( glm::length( held - expected ) < 2e-3f );
    // A joint the skeleton lacks: hung from the parent, and said once.
    CHECK( vec3( world.GetScene().Get<WorldTransform>( lost ).mMatrix[3] ) == vec3( 2.0f, 0.5f, 0.0f ) );
    f.Steps( world, 5 );
    size_t said = 0;
    for ( const LogEntry& entry : log.Entries() )
        said += entry.mText.find( "/strip/lost: bone_attachment: models/strip.glb has no joint tail" ) != string::npos;
    CHECK( said == 1 );

    // Taken off, it hangs from its parent again.
    world.GetScene().Remove<BoneAttachment>( sword );
    f.Steps( world, 1 );
    CHECK( vec3( world.GetScene().Get<WorldTransform>( sword ).mMatrix[3] ) == vec3( 2.0f, 0.5f, 0.0f ) );
}

TEST_CASE( "A world restored from a snapshot plays its animators on as the one it was taken from" )
{
    AnimationFixture f;
    const AssetId model = f.Strip();
    const AssetId graph = f.Graph( "anims/mix.anim", cBlend );
    Scene scene;
    const Entity strip = AnimationFixture::Animated( scene, model, graph );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    AnimationWorld& animation = world.Get<AnimationWorld>();
    REQUIRE( animation.TrySet( strip, "mix", 0.25f ) );
    f.Steps( world, 20 );
    const WorldSnapshot snapshot = world.Snapshot();

    f.Steps( world, 25 );
    const mat4 lower = *animation.TryJoint( strip, "lower" );
    const mat4 upper = *animation.TryJoint( strip, "upper" );
    REQUIRE( animation.TrySet( strip, "mix", 1.0f ) );
    f.Steps( world, 5 );

    world.Restore( snapshot );
    f.Steps( world, 25 );
    CHECK( *animation.TryJoint( strip, "lower" ) == lower );
    CHECK( *animation.TryJoint( strip, "upper" ) == upper );
}

TEST_CASE( "What keeps an animator from playing is said once, and a clip the model lacks holds the rest pose" )
{
    LogWatch log;
    AnimationFixture f;
    const AssetId strip = f.Strip();
    const AssetId box = f.ImportModel( "models/box.obj", "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n" );
    const AssetId running = f.Graph( "anims/run.anim", R"({ "states": { "run": { "clip": "run" } } })" );
    Scene scene;
    const Entity unskinned = AnimationFixture::Animated( scene, box, running, vec3( 0.0f ), "box" );
    const Entity missing = AnimationFixture::Animated( scene, strip, running );
    const Entity bare = AnimationFixture::Place( scene, "bare", Transform{} );
    scene.Add<Animator>( bare, Animator{ .mGraph = running, .mSpeed = 1 } );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Steps( world, 10 );

    const auto count = [&]( string_view text ) {
        size_t seen = 0;
        for ( const LogEntry& entry : log.Entries() )
            seen += entry.mText.find( text ) != string::npos;
        return seen;
    };
    CHECK( count( "animator: models/box.obj has no skin, and so no skeleton" ) == 1 );
    CHECK( count( "animator: models/strip.glb has no clip run (clips: bend, lean, walk)" ) == 1 );
    CHECK( count( "/bare: animator: its entity has no model to animate" ) == 1 );
    AnimationWorld& animation = world.Get<AnimationWorld>();
    CHECK_FALSE( animation.TryState( unskinned ) );
    CHECK_FALSE( world.GetScene().Has<SkinPose>( unskinned ) );
    // Played still, at rest.
    CHECK( animation.TryState( missing ) == "run"s );
    CHECK( AngleZ( *animation.TryJoint( missing, "upper" ) ) == 0.0f );
}

TEST_CASE( "A state with root motion says how fast its clips' root goes, in the world; the clip plays on the spot" )
{
    AnimationFixture f;
    const AssetId model = f.ImportModel( "models/walker.glb", SkinnedGlb(), R"({ "root_motion": "lower" })" );
    const AssetId graph = f.Graph( "anims/walk.anim", R"({
      "parameters": { "stop": false },
      "states": { "walk": { "clip": "walk", "root_motion": true }, "shuffle": { "clip": "walk" } },
      "transitions": [ { "from": "walk", "to": "shuffle", "when": "stop", "duration": 0 } ] })" );
    const AssetId script = f.Script( "scripts/walker.luau", R"(
function on_fixed_update( self, dt: number )
    local velocity = self.entity.animator.root_velocity
    record( string.format( "%.2f %.2f %.2f", velocity.x, velocity.y, velocity.z ) )
end
)" );
    Scene scene;
    const Entity walker = AnimationFixture::Animated( scene, model, graph );
    // Turned to face along X: the clip's +X is the world's -Z.
    scene.Get<Transform>( walker ).mRotation = vec3( 0.0f, glm::radians( 90.0f ), 0.0f );
    scene.Add<Script>( walker, Script{ .mAsset = script } );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Steps( world, 20 );

    AnimationWorld& animation = world.Get<AnimationWorld>();
    const AnimationRootMotion motion = animation.RootMotion( walker );
    CHECK( glm::length( motion.mVelocity - vec3( 0.0f, 0.0f, -1.0f ) ) < 0.01f );
    CHECK( motion.mTurn == doctest::Approx( 0.0f ) );
    // A script reads what the step before it asked for.
    REQUIRE( not f.mRecorded.empty() );
    CHECK( f.mRecorded.back() == "0.00 0.00 -1.00" );
    // On the spot: lower stays where it rests.
    CHECK( glm::length( vec3( ( *animation.TryJoint( walker, "lower" ) )[3] ) ) < 1e-3f );

    // A state without root motion moves nothing, on the spot as well.
    REQUIRE( animation.TrySet( walker, "stop", true ) );
    f.Steps( world, 5 );
    CHECK( animation.TryState( walker ) == "shuffle"s );
    CHECK( animation.RootMotion( walker ).mVelocity == vec3( 0.0f ) );
    CHECK( glm::length( vec3( ( *animation.TryJoint( walker, "lower" ) )[3] ) ) < 1e-3f );
}

TEST_CASE( "A Z-up rig's root turn comes out about the model's up, and its lean stays in the clip" )
{
    AnimationFixture f;
    const AssetId model = f.ImportModel( "models/turner.glb", SkinnedGlb( true ), R"({ "root_motion": "lower" })" );
    const AssetId graph = f.Graph(
        "anims/turn.anim", R"({ "states": { "turn": { "clip": "turn", "root_motion": true, "loop": false } } })" );
    Scene scene;
    const Entity turner = AnimationFixture::Animated( scene, model, graph );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Steps( world, 30 );
    AnimationWorld& animation = world.Get<AnimationWorld>();
    // Halfway, about the up at nearly a quarter turn a second - the keys are
    // eased between as quaternions, not as angles.
    CHECK( animation.RootMotion( turner ).mTurn == doctest::Approx( glm::radians( 90.0f ) ).epsilon( 0.1 ) );

    // Ended, it leans toward the model's +Z as the clip leans it - not turned
    // aside, and not tipped over by a turn taken for a roll.
    f.Steps( world, 40 );
    const vec3 upper( ( *animation.TryJoint( turner, "upper" ) )[3] );
    CHECK( glm::length( upper - vec3( 0.0f, 0.8660254f, 0.5f ) ) < 0.01f );
    CHECK( animation.RootMotion( turner ).mTurn == doctest::Approx( 0.0f ) );
}

namespace
{
// Somebody a meter and a half tall looking down +Z: hips, a back, a head, two
// legs with feet, and the physics under them.
struct BodyFixture : AnimationFixture
{
    AssetId mModel;
    AssetId mGraph;

    BodyFixture() : AnimationFixture( true )
    {
        mModel = ImportModel( "models/body.glb", RigGlb( { { "Hips", -1, vec3( 0, 0.9f, 0 ) },
                                                           { "Spine", 0, vec3( 0, 0.2f, 0 ) },
                                                           { "Head", 1, vec3( 0, 0.4f, 0 ) },
                                                           { "LeftUpLeg", 0, vec3( 0.2f, 0, 0 ) },
                                                           { "LeftLeg", 3, vec3( 0, -0.4f, 0.02f ) },
                                                           { "LeftFoot", 4, vec3( 0, -0.4f, -0.02f ) },
                                                           { "LeftToeBase", 5, vec3( 0, -0.05f, 0.15f ) },
                                                           { "RightUpLeg", 0, vec3( -0.2f, 0, 0 ) },
                                                           { "RightLeg", 7, vec3( 0, -0.4f, 0.02f ) },
                                                           { "RightFoot", 8, vec3( 0, -0.4f, -0.02f ) },
                                                           { "RightToeBase", 9, vec3( 0, -0.05f, 0.15f ) } } ) );
        mGraph = Graph( "anims/stand.anim", R"({ "states": { "stand": { "clip": "stand" } } })" );
    }

    // Where a joint is drawn, in the world, with no animator to ask.
    vec3 SkinnedAt( World& world, Entity entity, AssetId modelId, string_view name )
    {
        const auto model = mAssets.LoadNow<ModelAsset>( modelId );
        const vector<ModelJoint>& joints = model.TryGet()->mJoints;
        const auto found = ranges::find( joints, name, &ModelJoint::mName );
        REQUIRE( found != joints.end() );
        const mat4 pose =
            world.GetScene().Get<SkinPose>( entity ).mMatrices[static_cast<size_t>( found - joints.begin() )] *
            glm::inverse( found->mInverseBind );
        return vec3( ComputeWorldMatrix( world.GetScene(), entity ) * pose[3] );
    }

    static void Ground( Scene& scene, string_view name, vec3 top, vec3 size, vec3 rotation = vec3( 0.0f ) )
    {
        const Entity ground =
            Place( scene, name, Transform{ .mPosition = top - vec3( 0, size.y / 2, 0 ), .mRotation = rotation } );
        scene.Add<BoxCollider>( ground, BoxCollider{ .mSize = size } );
    }

    static vec3 At( World& world, Entity body, string_view joint )
    {
        return vec3( ComputeWorldMatrix( world.GetScene(), body ) *
                     world.Get<AnimationWorld>().TryJoint( body, joint ).value()[3] );
    }
};
}

TEST_CASE( "foot_ik sets each foot on the ground under it, the pelvis down for the lower" )
{
    BodyFixture f;
    Scene scene;
    const Entity body = AnimationFixture::Animated( scene, f.mModel, f.mGraph );
    // The left foot over a step 20 cm down, the right on the level.
    BodyFixture::Ground( scene, "low", vec3( 1.0f, -0.2f, 0 ), vec3( 2, 1, 4 ) );
    BodyFixture::Ground( scene, "high", vec3( -1.0f, 0, 0 ), vec3( 2, 1, 4 ) );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Frames( world, 60 );
    CHECK( BodyFixture::At( world, body, "LeftFoot" ).y == doctest::Approx( 0.1f ).epsilon( 0.01 ) );

    world.GetScene().Add<FootIk>( body );
    f.Frames( world, 90 );
    const vec3 left = BodyFixture::At( world, body, "LeftFoot" );
    const vec3 right = BodyFixture::At( world, body, "RightFoot" );
    CHECK( left.y == doctest::Approx( -0.1f ).epsilon( 0.02 ) );
    CHECK( right.y == doctest::Approx( 0.1f ).epsilon( 0.02 ) );
    CHECK( abs( left.x - 0.2f ) < 0.005f );
    CHECK( abs( left.z ) < 0.005f );
    CHECK( abs( right.z ) < 0.005f );
    CHECK( BodyFixture::At( world, body, "Hips" ).y == doctest::Approx( 0.7f ).epsilon( 0.02 ) );
    // The bent knee goes forward, the leg as long as it was.
    const vec3 knee = BodyFixture::At( world, body, "RightLeg" );
    CHECK( knee.z > 0.1f );
    CHECK( glm::length( right - knee ) == doctest::Approx( 0.4005f ).epsilon( 0.005 ) );
    // The feet lie flat still.
    CHECK( BodyFixture::At( world, body, "RightToeBase" ).y - right.y == doctest::Approx( -0.05f ).epsilon( 0.02 ) );

    // Not asked for, as the clip has it.
    world.GetScene().Get<FootIk>( body ).mWeight = 0;
    f.Frames( world, 2 );
    CHECK( BodyFixture::At( world, body, "LeftFoot" ).y == doctest::Approx( 0.1f ).epsilon( 0.01 ) );
}

TEST_CASE( "foot_ik lays the feet along a slope, and leaves them alone in the air" )
{
    BodyFixture f;
    Scene scene;
    const Entity body = AnimationFixture::Animated( scene, f.mModel, f.mGraph );
    // Up toward -Z: the toes, before the heels, point down it.
    const f32 slope = glm::radians( 20.0f );
    BodyFixture::Ground( scene, "slope", vec3( 0, 0, 0 ), vec3( 6, 0.02f, 6 ), vec3( slope, 0, 0 ) );
    scene.Add<FootIk>( body );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Frames( world, 90 );
    const vec3 foot = BodyFixture::At( world, body, "LeftFoot" );
    const vec3 toe = BodyFixture::At( world, body, "LeftToeBase" ) - foot;
    // At rest they lie atan( 5 / 15 ) under the level.
    CHECK( atan2( -toe.y, toe.z ) == doctest::Approx( atan2( 0.05f, 0.15f ) + slope ).epsilon( 0.03 ) );

    // Nothing under it within reach.
    world.GetScene().Get<Transform>( body ).mPosition.y = 3;
    f.Frames( world, 90 );
    CHECK( BodyFixture::At( world, body, "LeftFoot" ).y == doctest::Approx( 3.1f ).epsilon( 0.001 ) );
}

TEST_CASE( "Put up a step at once, foot_ik has the body come up after it rather than jump" )
{
    BodyFixture f;
    Scene scene;
    const Entity body = AnimationFixture::Animated( scene, f.mModel, f.mGraph, vec3( 0, 0, -1 ) );
    BodyFixture::Ground( scene, "low", vec3( 0, 0, -2 ), vec3( 4, 1, 4 ) );
    BodyFixture::Ground( scene, "high", vec3( 0, 0.2f, 2 ), vec3( 4, 1, 4 ) );
    scene.Add<FootIk>( body );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Frames( world, 60 );
    f32 last = BodyFixture::At( world, body, "Head" ).y;
    CHECK( last == doctest::Approx( 1.5f ).epsilon( 0.01 ) );
    world.GetScene().Get<Transform>( body ).mPosition = vec3( 0, 0.2f, 0.5f );
    f32 fastest = 0;
    for ( u32 frame = 0; frame < 60; ++frame )
    {
        f.Frames( world, 1 );
        const f32 now = BodyFixture::At( world, body, "Head" ).y;
        if ( abs( now - last ) > fastest )
            fastest = abs( now - last );
        last = now;
    }
    CHECK( fastest < 0.05f );
    CHECK( last == doctest::Approx( 1.7f ).epsilon( 0.01 ) );
}

TEST_CASE( "look_at turns the head to its target within its limit, and lets go of one behind" )
{
    BodyFixture f;
    Scene scene;
    const Entity body = AnimationFixture::Animated( scene, f.mModel, f.mGraph );
    const Entity target = AnimationFixture::Place( scene, "bird", Transform{ .mPosition = vec3( 3, 1.5f, 3 ) } );
    scene.Add<LookAt>( body, LookAt{ .mTarget = EntityPath{ *Text::TryFrom( "../bird" ) } } );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Frames( world, 120 );
    const auto facing = [&]( string_view joint ) {
        return vec3( world.Get<AnimationWorld>().TryJoint( body, joint ).value()[2] );
    };
    const vec3 to = glm::normalize( vec3( 3, 1.5f, 3 ) - BodyFixture::At( world, body, "Head" ) );
    CHECK( glm::dot( glm::normalize( facing( "Head" ) ), to ) > 0.999f );
    // The back turned with it, less far; the hips not at all.
    const auto yaw = [&]( string_view joint ) { return atan2( facing( joint ).x, facing( joint ).z ); };
    CHECK( yaw( "Spine" ) > 0.1f );
    CHECK( yaw( "Spine" ) < 0.5f );
    CHECK( abs( yaw( "Hips" ) ) < 1e-4f );

    world.GetScene().Get<Transform>( target ).mPosition = vec3( 0.1f, 1.5f, -3 );
    f.Frames( world, 180 );
    CHECK( abs( yaw( "Head" ) ) < 0.01f );
}

TEST_CASE( "limb_ik brings a foot to its entity, as much as its weight, and says a bone there is not" )
{
    BodyFixture f;
    LogWatch log;
    Scene scene;
    const Entity body = AnimationFixture::Animated( scene, f.mModel, f.mGraph, vec3( 5, 0, 0 ) );
    const Entity pedal =
        AnimationFixture::Place( scene, "pedal", Transform{ .mPosition = vec3( 0.25f, 0.4f, 0.3f ) }, body );
    scene.Add<LimbIk>( pedal, LimbIk{ .mBone = "LeftFoot", .mWeight = 1, .mTurn = false } );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Frames( world, 2 );
    CHECK( glm::length( BodyFixture::At( world, body, "LeftFoot" ) - vec3( 5.25f, 0.4f, 0.3f ) ) < 0.002f );
    // The knee before it, the other leg as it was.
    CHECK( BodyFixture::At( world, body, "LeftLeg" ).z > 0.3f );
    CHECK( BodyFixture::At( world, body, "RightFoot" ).y == doctest::Approx( 0.1f ).epsilon( 0.01 ) );
    world.GetScene().Get<LimbIk>( pedal ).mWeight = 0.5f;
    f.Frames( world, 1 );
    CHECK( BodyFixture::At( world, body, "LeftFoot" ).y == doctest::Approx( 0.25f ).epsilon( 0.01 ) );
    // Turned with its entity, when it is asked to be.
    world.GetScene().Get<LimbIk>( pedal ) = LimbIk{ .mBone = "LeftFoot", .mWeight = 1, .mTurn = true };
    world.GetScene().Get<Transform>( pedal ).mRotation = vec3( 0, 0.5f, 0 );
    f.Frames( world, 1 );
    const Entity probe = AnimationFixture::Place( world.GetScene(), "probe", Transform{}, body );
    world.GetScene().Add<BoneAttachment>( probe, BoneAttachment{ .mBone = "LeftFoot" } );
    f.Frames( world, 2 );
    const vec3 ahead = vec3( ComputeWorldMatrix( world.GetScene(), probe ) * vec4( 0, 0, 1, 0 ) );
    CHECK( ahead.x == doctest::Approx( sin( 0.5f ) ).epsilon( 0.01 ) );
    CHECK( ahead.z == doctest::Approx( cos( 0.5f ) ).epsilon( 0.01 ) );
    // Out of reach, it stretches for it.
    world.GetScene().Get<LimbIk>( pedal ).mWeight = 1;
    world.GetScene().Get<Transform>( pedal ).mPosition = vec3( 0.2f, 0.9f, 3 );
    f.Frames( world, 1 );
    CHECK( BodyFixture::At( world, body, "LeftFoot" ).z == doctest::Approx( 0.8f ).epsilon( 0.02 ) );

    world.GetScene().Get<LimbIk>( pedal ).mBone = "LeftFin";
    f.Frames( world, 3 );
    CHECK( log.Saw( LogLevel::Error, { "limb_ik", "has no joint LeftFin (joints: " } ) );
}

TEST_CASE(
    "A ragdoll's bones are the animator's pose: what is attached hangs on them, and let go it rises out of them" )
{
    BodyFixture f;
    Scene scene;
    const Entity body = AnimationFixture::Animated( scene, f.mModel, f.mGraph, vec3( 0, 0, 0 ) );
    scene.Add<Ragdoll>( body );
    BodyFixture::Ground( scene, "ground", vec3( 0 ), vec3( 20, 1, 20 ) );
    const Entity hat = AnimationFixture::Place( scene, "hat", Transform{}, body );
    scene.Add<BoneAttachment>( hat, BoneAttachment{ .mBone = "Head" } );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Frames( world, 3 );
    const auto hatAt = [&] { return vec3( ComputeWorldMatrix( world.GetScene(), hat )[3] ); };
    const auto activate = [&]( bool active ) {
        const ComponentTypes& types = f.mApp.GetComponentTypes();
        REQUIRE( types.TrySetField( world.GetScene(), body, *types.TryFind( "ragdoll"_n ),
                                    *FieldPath::TryParse( "active" ), MetaAny( active ) ) );
    };
    CHECK( hatAt().y == doctest::Approx( 1.5f ).epsilon( 0.01 ) );
    CHECK_FALSE( world.Get<PhysicsWorld>().TryRagdollLies( body ) );

    activate( true );
    f.Frames( world, 1 );
    REQUIRE( world.Get<PhysicsWorld>().TryPushRagdoll( body, vec3( 0, 0, -150 ) ) );
    f.Frames( world, 180 );
    const vec3 fallen = hatAt();
    CHECK( fallen.y < 0.6f );
    CHECK( glm::distance( fallen, BodyFixture::At( world, body, "Head" ) ) < 1e-3f );
    const auto liesMaybe = world.Get<PhysicsWorld>().TryRagdollLies( body );
    REQUIRE( liesMaybe );
    CHECK( glm::distance( liesMaybe->mPosition, BodyFixture::At( world, body, "Hips" ) ) < 0.02f );

    // Let go: the first frame where it lay, though its entity has gone there
    // and the clip stands; then up to the clip, with no jump on the way.
    activate( false );
    f.Frames( world, 1 );
    CHECK( glm::distance( hatAt(), fallen ) < 0.1f );
    vec3 last = hatAt();
    f32 most = 0;
    for ( u32 frame = 0; frame < 40; ++frame )
    {
        f.Frames( world, 1 );
        most = glm::max( most, glm::distance( hatAt(), last ) );
        last = hatAt();
    }
    CHECK( most < 0.25f );
    CHECK( last.y - BodyFixture::At( world, body, "Hips" ).y == doctest::Approx( 0.6f ).epsilon( 0.01 ) );
    CHECK_FALSE( world.GetScene().Has<RagdollPose>( body ) );
}

TEST_CASE( "flinch gives the way it is struck, from the blow's height, and comes back" )
{
    BodyFixture f;
    Scene scene;
    const Entity body = AnimationFixture::Animated( scene, f.mModel, f.mGraph, vec3( 3, 0, 0 ) );
    scene.Add<Flinch>( body );
    scene.Add<FootIk>( body );
    BodyFixture::Ground( scene, "ground", vec3( 0 ), vec3( 20, 1, 20 ) );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Frames( world, 30 );
    const vec3 head = BodyFixture::At( world, body, "Head" );
    const vec3 foot = BodyFixture::At( world, body, "LeftFoot" );
    const vec3 hips = BodyFixture::At( world, body, "Hips" );
    REQUIRE( world.Get<AnimationWorld>().TryFlinch( body, vec3( 3, 1.4f, 0.1f ), vec3( 0, 0, -60 ) ) );
    f32 back = 0;
    f32 pelvis = 0;
    for ( u32 frame = 0; frame < 20; ++frame )
    {
        f.Frames( world, 1 );
        back = glm::min( back, BodyFixture::At( world, body, "Head" ).z - head.z );
        pelvis = glm::min( pelvis, BodyFixture::At( world, body, "Hips" ).z - hips.z );
        CHECK( glm::distance( BodyFixture::At( world, body, "LeftFoot" ), foot ) < 0.01f );
    }
    CHECK( back < -0.05f );
    CHECK( back > -0.4f );
    CHECK( pelvis < -0.01f );
    f.Frames( world, 60 );
    CHECK( glm::distance( BodyFixture::At( world, body, "Head" ), head ) < 0.005f );

    world.GetScene().Remove<Flinch>( body );
    CHECK_FALSE( world.Get<AnimationWorld>().TryFlinch( body, vec3( 3, 1.4f, 0 ), vec3( 0, 0, -60 ) ) );
}

TEST_CASE( "spring_bones hang and swing with no animator, keep their length, and stay out of the body" )
{
    BodyFixture f;
    LogWatch log;
    // A tail straight back at rest, 30 cm a bone.
    const AssetId tail = f.ImportModel( "models/tail.glb", RigGlb( { { "Root", -1, vec3( 0, 0, 0 ) },
                                                                     { "TailA", 0, vec3( 0, 0, -0.1f ) },
                                                                     { "TailB", 1, vec3( 0, 0, -0.3f ) },
                                                                     { "TailC", 2, vec3( 0, 0, -0.3f ) } } ) );
    Scene scene;
    const Entity body = AnimationFixture::Animated( scene, f.mModel, f.mGraph, vec3( 0, 0, 0 ) );
    const Entity cloak =
        AnimationFixture::Place( scene, "tail", Transform{ .mPosition = vec3( 0, 1.2f, -0.05f ) }, body );
    scene.Add<Model>( cloak, Model{ .mAsset = tail, .mMaterials = {}, .mTint = {} } );
    scene.Add<SpringBones>( cloak,
                            SpringBones{ .mBones = { "TailA" }, .mStiffness = 0, .mLimit = 3, .mCollides = false } );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Frames( world, 1 );
    const auto at = [&]( string_view joint ) { return f.SkinnedAt( world, cloak, tail, joint ); };
    // Out where the model has it, falling.
    CHECK( at( "TailC" ).z == doctest::Approx( -0.75f ).epsilon( 0.02 ) );
    f.Frames( world, 240 );
    CHECK( at( "TailC" ).y == doctest::Approx( 0.6f ).epsilon( 0.03 ) );
    CHECK( glm::distance( at( "TailB" ), at( "TailC" ) ) == doctest::Approx( 0.3f ).epsilon( 0.001 ) );
    // Its entity hurried forward leaves it behind.
    world.GetScene().Get<Transform>( body ).mPosition.z = 0.5f;
    f.Frames( world, 2 );
    CHECK( at( "TailC" ).z < 0.2f );
    f.Frames( world, 240 );
    CHECK( at( "TailC" ).z == doctest::Approx( 0.35f ).epsilon( 0.1 ) );
    // Nothing of it moves while the game stands, though its frames go on.
    world.GetScene().Get<Transform>( body ).mPosition.z = 0;
    f.Frames( world, 3 );
    world.SetPaused( true );
    const vec3 stood = at( "TailC" );
    f.Frames( world, 30 );
    CHECK( glm::distance( at( "TailC" ), stood ) < 1e-4f );
    world.SetPaused( false );
    f.Frames( world, 240 );
    // Stiff, it stands out again.
    world.GetScene().Get<SpringBones>( cloak ).mStiffness = 1;
    f.Frames( world, 120 );
    CHECK( at( "TailC" ).z < -0.2f );

    world.GetScene().Get<SpringBones>( cloak ).mBones = { "TailZ" };
    f.Frames( world, 3 );
    CHECK( log.Saw( LogLevel::Error, { "spring_bones", "has no joint TailZ (joints: " } ) );
}

TEST_CASE( "Swinging bones lie on the ground when what they hang from is by it" )
{
    BodyFixture f;
    const AssetId strap = f.ImportModel( "models/strap.glb", RigGlb( { { "Root", -1, vec3( 0 ) },
                                                                       { "A", 0, vec3( 0, -0.05f, 0 ) },
                                                                       { "B", 1, vec3( 0, -0.3f, 0 ) },
                                                                       { "C", 2, vec3( 0, -0.3f, 0 ) } } ) );
    Scene scene;
    // In a character's way: his own capsule is not the ground.
    const Entity wearer = AnimationFixture::Place( scene, "wearer", Transform{} );
    scene.Add<CharacterController>( wearer );
    const Entity body = AnimationFixture::Animated( scene, f.mModel, f.mGraph );
    REQUIRE( TrySetParent( scene, body, wearer ) );
    const Entity entity =
        AnimationFixture::Place( scene, "strap", Transform{ .mPosition = vec3( 0.02f, 0.4f, 0 ) }, body );
    scene.Add<Model>( entity, Model{ .mAsset = strap, .mMaterials = {}, .mTint = {} } );
    scene.Add<SpringBones>( entity, SpringBones{ .mBones = { "A" }, .mStiffness = 0, .mLimit = 3, .mRadius = 0.02f } );
    BodyFixture::Ground( scene, "ground", vec3( 0 ), vec3( 20, 1, 20 ) );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Frames( world, 120 );
    CHECK( f.SkinnedAt( world, entity, strap, "C" ).y > 0.0f );
    CHECK( f.SkinnedAt( world, entity, strap, "C" ).y < 0.1f );

    // Fallen, his own bones are not it either: it lies where he does.
    scene = Scene{};
    const Entity fallen = AnimationFixture::Animated( scene, f.mModel, f.mGraph );
    scene.Add<Ragdoll>( fallen, Ragdoll{ .mActive = true } );
    const Entity worn = AnimationFixture::Place( scene, "strap", Transform{}, fallen );
    scene.Add<BoneAttachment>( worn, BoneAttachment{ .mBone = "Head" } );
    scene.Add<Model>( worn, Model{ .mAsset = strap, .mMaterials = {}, .mTint = {} } );
    scene.Add<SpringBones>( worn, SpringBones{ .mBones = { "A" }, .mStiffness = 0, .mLimit = 3, .mRadius = 0.02f } );
    BodyFixture::Ground( scene, "ground", vec3( 0 ), vec3( 20, 1, 20 ) );
    World lying( f.mApp, std::move( scene ) );
    f.Settle( lying );
    f.Frames( lying, 240 );
    CHECK( BodyFixture::At( lying, fallen, "Head" ).y < 0.5f );
    CHECK( f.SkinnedAt( lying, worn, strap, "C" ).y > 0.0f );
}

TEST_CASE( "A shake dies out along a chain of springs, at any frame rate alike" )
{
    BodyFixture f;
    vector<RigJoint> rope{ { "Root", -1, vec3( 0 ) }, { "R0", 0, vec3( 0, -0.05f, 0 ) } };
    i32 link = 1;
    for ( const string_view name : { "R1", "R2", "R3", "R4", "R5", "R6", "R7", "R8" } )
        rope.push_back( { name, link++, vec3( 0, -0.15f, 0 ) } );
    const AssetId model = f.ImportModel( "models/rope.glb", RigGlb( rope ) );
    const auto swung = [&]( u32 framesPerSecond ) {
        Scene scene;
        const Entity holder = AnimationFixture::Place( scene, "holder", Transform{} );
        const Entity entity =
            AnimationFixture::Place( scene, "rope", Transform{ .mPosition = vec3( 0, 3, 0 ) }, holder );
        scene.Add<Model>( entity, Model{ .mAsset = model, .mMaterials = {}, .mTint = {} } );
        scene.Add<SpringBones>( entity,
                                SpringBones{ .mBones = { "R0" }, .mStiffness = 0, .mDamping = 0.15f, .mLimit = 3 } );
        World world( f.mApp, std::move( scene ) );
        f.Settle( world );
        // Shaken two centimeters, as fast as a link of it swings.
        f32 most = 0;
        for ( u32 frame = 0; frame < framesPerSecond * 4; ++frame )
        {
            const f32 time = static_cast<f32>( frame ) / static_cast<f32>( framesPerSecond );
            world.GetScene().Get<Transform>( holder ).mPosition.x = 0.02f * sin( 8.0f * time );
            f.mApp.GetJobs().RunMainQueue();
            world.Frame( 1.0 / framesPerSecond );
            most = glm::max( most, abs( f.SkinnedAt( world, entity, model, "R8" ).x ) );
        }
        return most;
    };
    const f32 at60 = swung( 60 );
    CHECK( at60 < 0.12f );
    CHECK( swung( 30 ) < 0.12f );
    CHECK( swung( 144 ) == doctest::Approx( at60 ).epsilon( 0.35 ) );
}

TEST_CASE( "A swinging bone lies on the body it hangs on rather than go into it" )
{
    BodyFixture f;
    // Its bone level and its skin a corner off it: as thick as that.
    const AssetId log = f.ImportModel(
        "models/log.glb", RigGlb( { { "Log", -1, vec3( 0, 0, 0 ) }, { "LogEnd", 0, vec3( 0, 0, -1 ) } } ) );
    const AssetId tail = f.ImportModel( "models/strap.glb", RigGlb( { { "Root", -1, vec3( 0, 0, 0 ) },
                                                                      { "StrapA", 0, vec3( 0.1f, 0, 0 ) },
                                                                      { "StrapB", 1, vec3( 0.3f, 0, 0 ) } } ) );
    Scene scene;
    const Entity body = AnimationFixture::Animated( scene, log, f.mGraph );
    // Over it and across, its free end swinging down through where it is.
    const Entity strap =
        AnimationFixture::Place( scene, "strap", Transform{ .mPosition = vec3( -0.35f, 0.15f, -0.5f ) }, body );
    scene.Add<Model>( strap, Model{ .mAsset = tail, .mMaterials = {}, .mTint = {} } );
    scene.Add<SpringBones>( strap,
                            SpringBones{ .mBones = { "StrapA" }, .mStiffness = 0, .mLimit = 3, .mRadius = 0.1f } );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    const auto end = [&] { return f.SkinnedAt( world, strap, tail, "StrapB" ); };
    f32 nearest = 1;
    for ( u32 frame = 0; frame < 120; ++frame )
    {
        f.Frames( world, 1 );
        nearest = glm::min( nearest, glm::length( vec2( end().x, end().y ) ) );
    }
    CHECK( nearest > 0.09f );
    world.GetScene().Get<SpringBones>( strap ).mCollides = false;
    f.Frames( world, 120 );
    CHECK( end().y == doctest::Approx( -0.15f ).epsilon( 0.05 ) );
}

TEST_CASE( "lean tips the body into a start and has it upright again at an even pace" )
{
    BodyFixture f;
    Scene scene;
    const Entity body = AnimationFixture::Animated( scene, f.mModel, f.mGraph );
    scene.Add<Lean>( body );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Frames( world, 10 );
    const auto tipped = [&] {
        const mat4 head = world.Get<AnimationWorld>().TryJoint( body, "Head" ).value();
        return atan2( head[1].x, head[1].y );
    };
    const auto run = [&]( u32 frames ) {
        for ( u32 frame = 0; frame < frames; ++frame )
        {
            world.GetScene().Get<Transform>( body ).mPosition.x += 4.0f / 60.0f;
            f.Frames( world, 1 );
        }
    };
    CHECK( abs( tipped() ) < 1e-3f );
    run( 12 );
    CHECK( tipped() > 0.1f );
    CHECK( tipped() <= 0.2f );
    run( 120 );
    CHECK( abs( tipped() ) < 0.01f );
    // Stopped dead, it leans back.
    f.Frames( world, 12 );
    CHECK( tipped() < -0.1f );
}

TEST_CASE( "What animation gives scripts is declared, and a typed script using it passes the strict check" )
{
    AnimationFixture f;
    const string declarations = WriteScriptDeclarations( f.mApp );
    CHECK( declarations.find( "    function set(self, parameter: string, value: number | boolean): ()\n" ) !=
           string::npos );
    CHECK( declarations.find( "    function layer_state(self, layer: string): string?\n    state: string?\n    "
                              "root_velocity: vector\n    root_turn: number\n" ) != string::npos );
    CHECK( declarations.find( "--     on_animation_event( self, name: string )\n" ) != string::npos );

    const Importer importer =
        ScriptImporter( ScriptCheck{ .mDeclarations = declarations, .mAliases = {}, .mRead = {}, .mAssetOf = {} } );
    const string source = R"(
local P = props { speed = 3 }
type Self = typeof( P ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    local animator = self.entity.animator
    animator:set( "speed", self.speed )
    animator:set( "grounded", true )
    if animator.state == "idle" then
        animator:trigger( "wave" )
    end
    animator.speed = 2
end

function on_animation_event( self: Self, name: string )
    print( name )
end
)";
    const auto importedMaybe = importer.mImport( source, Json(), *AssetPath::TryFrom( "scripts/hero.luau" ) );
    REQUIRE_MESSAGE( importedMaybe, importedMaybe.error() );
    string wrong = source;
    wrong.replace( wrong.find( "animator:trigger( \"wave\" )" ), 26, "animator:trigger( 1 )" );
    CHECK_FALSE( importer.mImport( wrong, Json(), *AssetPath::TryFrom( "scripts/hero.luau" ) ) );
}

TEST_CASE( "A clips asset's names read without its clips: what the editor offers a state" )
{
    const string bytes = WriteClipsAsset( { ImportedClip{ .mName = "walk", .mDuration = 1, .mAnimation = "" },
                                            ImportedClip{ .mName = "run", .mDuration = 0.5f, .mAnimation = "" } } );
    CHECK( ClipNames( bytes ) == vector<string>{ "walk", "run" } );
    CHECK( ClipNames( "junk" ).empty() );
    CHECK( ClipNames( bytes.substr( 0, bytes.size() - 1 ) ).empty() );
}

TEST_CASE( "A script that sets a parameter each frame leaves the transition as eased as with none" )
{
    const auto angles = []( bool sets ) {
        AnimationFixture f;
        const AssetId model = f.Strip();
        const AssetId graph = f.Graph( "anims/relax.anim", R"({
          "parameters": { "relax": "trigger", "speed": 0 },
          "states": { "bend": { "clip": "bend", "loop": false }, "rest": {} },
          "transitions": [ { "from": "bend", "to": "rest", "when": "relax", "duration": 0.5 } ] })" );
        const AssetId script = f.Script( "scripts/walker.luau", R"(
function on_update( self )
    self.entity.animator:set( "speed", 1 )
end
)" );
        Scene scene;
        const Entity strip = AnimationFixture::Animated( scene, model, graph );
        if ( sets )
            scene.Add<Script>( strip, Script{ .mAsset = script } );
        World world( f.mApp, std::move( scene ) );
        f.Settle( world );
        AnimationWorld& animation = world.Get<AnimationWorld>();
        const auto angle = [&] {
            return AngleZ( glm::inverse( *animation.TryJoint( strip, "lower" ) ) *
                           *animation.TryJoint( strip, "upper" ) );
        };
        f.Steps( world, 40 );
        vector<f32> seen{ angle() };
        REQUIRE( animation.TryTrigger( strip, "relax" ) );
        f.Steps( world, 1 );
        for ( u32 frame = 0; frame < 12; ++frame )
        {
            f.Frames( world, 1 );
            seen.push_back( angle() );
        }
        return seen;
    };
    const vector<f32> alone = angles( false ), set = angles( true );
    REQUIRE( alone.front() > 0.5f );
    CHECK( alone[3] > alone.front() * 0.5f );
    CHECK( alone.back() < alone.front() * 0.9f );
    for ( size_t frame = 0; frame < alone.size(); ++frame )
    {
        CAPTURE( frame );
        CHECK( set[frame] == doctest::Approx( alone[frame] ).epsilon( 0.001 ) );
    }
}

TEST_CASE( "A graph made again goes on from its state by name; one that lost it starts over from its entry" )
{
    AnimationFixture f;
    const AssetId model = f.Strip();
    const AssetId graph = f.Graph( "anims/moods.anim", R"({
  "parameters": { "calm": true },
  "entry": "rest",
  "states": { "rest": {}, "bend": { "clip": "bend" }, "lean": { "clip": "lean" } },
  "transitions": [ { "from": "rest", "to": "lean", "when": "!calm" } ]
})" );
    Scene scene;
    const Entity strip = AnimationFixture::Animated( scene, model, graph );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    AnimationWorld& animation = world.Get<AnimationWorld>();
    REQUIRE( animation.TrySet( strip, "calm", false ) );
    f.Steps( world, 3 );
    REQUIRE( animation.TryState( strip ) == "lean"s );

    // Its states in another order, bend gone, a parameter added before calm:
    // still leaning, calm still false.
    f.Graph( "anims/moods.anim", R"({
  "parameters": { "speed": 0, "calm": true },
  "entry": "rest",
  "states": { "lean": { "clip": "lean" }, "rest": {} },
  "transitions": [ { "from": "lean", "to": "rest", "when": "calm" } ]
})" );
    REQUIRE( f.mAssets.TryReload( *AssetPath::TryFrom( "anims/moods.anim" ) ) );
    f.Steps( world, 3 );
    CHECK( animation.TryState( strip ) == "lean"s );

    // Lean gone: from the entry again.
    f.Graph( "anims/moods.anim", R"({ "entry": "rest", "states": { "rest": {}, "bend": { "clip": "bend" } } })" );
    REQUIRE( f.mAssets.TryReload( *AssetPath::TryFrom( "anims/moods.anim" ) ) );
    f.Steps( world, 3 );
    CHECK( animation.TryState( strip ) == "rest"s );
}

TEST_CASE(
    "A body small on the screen is posed less often, one out of sight seldom, and one the game goes by each frame" )
{
    AnimationFixture f;
    const AssetId model = f.Strip();
    const AssetId graph = f.Graph( "anims/bend.anim", R"({ "states": { "bend": { "clip": "bend" } } })" );
    Scene scene;
    const Entity near = AnimationFixture::Animated( scene, model, graph, vec3( 0, 0, -4 ), "near" );
    const Entity far = AnimationFixture::Animated( scene, model, graph, vec3( 0, 0, -60 ), "far" );
    const Entity behind = AnimationFixture::Animated( scene, model, graph, vec3( 0, 0, 10 ), "behind" );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    const AnimationWorld& animation = world.Get<AnimationWorld>();
    RenderScene& drawn = world.Get<RenderScene>();
    // A second of frames, as drawn by a camera at the origin looking along
    // -Z, and how many times each body moved.
    const auto count = [&]( bool looked ) {
        array<u32, 4> posed{};
        array<opt<mat4>, 3> before;
        for ( u32 frame = 0; frame < 60; ++frame )
        {
            if ( looked )
                drawn.mSeenFrom.push_back( RenderEye{ .mCamera = {}, .mAspect = 1.6f } );
            f.Frames( world, 1 );
            posed[3] += animation.PosedCount();
            const array<Entity, 3> bodies{ near, far, behind };
            for ( size_t body = 0; body < 3; ++body )
            {
                const auto jointMaybe = animation.TryJoint( bodies[body], "upper" );
                posed[body] += jointMaybe != before[body] ? 1 : 0;
                before[body] = jointMaybe;
            }
        }
        return posed;
    };
    // No one looked: each frame all of them.
    CHECK( count( false )[3] == 180 );

    const array<u32, 4> looked = count( true );
    CHECK( looked[0] >= 58 );
    CHECK( looked[1] >= 11 );
    CHECK( looked[1] <= 14 );
    CHECK( looked[2] >= 9 );
    CHECK( looked[2] <= 12 );
    CHECK( looked[3] < 90 );
    // And it bends as far as the clip has it by then, not slower.
    CHECK( AngleZ( *animation.TryJoint( far, "upper" ) ) ==
           doctest::Approx( AngleZ( *animation.TryJoint( near, "upper" ) ) ).epsilon( 0.15 ) );

    world.GetScene().Get<Animator>( behind ).mEveryFrame = true;
    CHECK( count( true )[2] >= 58 );
}

namespace
{
// A body of a skeleton's own names and rest: legs under the hips, the spine,
// a neck, and arms out along `arm` - level for a T, down for an A.
vector<RigJoint> Body( const vector<string_view>& names, vec3 arm, f32 size )
{
    const vec3 out = arm * 0.3f * size;
    const vec3 other( -out.x, out.y, out.z );
    return { { names[0], -1, vec3( 0, 1.0f, 0 ) * size },
             { names[1], 0, vec3( 0, 0.2f, 0 ) * size },
             { names[2], 1, vec3( 0, 0.4f, 0 ) * size },
             { names[3], 1, vec3( 0.2f, 0.3f, 0 ) * size },
             { names[4], 3, out },
             { names[5], 4, out },
             { names[6], 1, vec3( -0.2f, 0.3f, 0 ) * size },
             { names[7], 6, other },
             { names[8], 7, other },
             { names[9], 0, vec3( 0.1f, 0, 0 ) * size },
             { names[10], 9, vec3( 0, -0.5f, 0 ) * size },
             { names[11], 10, vec3( 0, -0.5f, 0 ) * size },
             { names[12], 0, vec3( -0.1f, 0, 0 ) * size },
             { names[13], 12, vec3( 0, -0.5f, 0 ) * size },
             { names[14], 13, vec3( 0, -0.5f, 0 ) * size } };
}

const vector<string_view> cMixamo{ "mixamorig:Hips",       "mixamorig:Spine",        "mixamorig:Neck",
                                   "mixamorig:LeftArm",    "mixamorig:LeftForeArm",  "mixamorig:LeftHand",
                                   "mixamorig:RightArm",   "mixamorig:RightForeArm", "mixamorig:RightHand",
                                   "mixamorig:LeftUpLeg",  "mixamorig:LeftLeg",      "mixamorig:LeftFoot",
                                   "mixamorig:RightUpLeg", "mixamorig:RightLeg",     "mixamorig:RightFoot" };
const vector<string_view> cUnreal{ "pelvis", "spine_01",   "neck_01",    "upperarm_l", "lowerarm_l",
                                   "hand_l", "upperarm_r", "lowerarm_r", "hand_r",     "thigh_l",
                                   "calf_l", "foot_l",     "thigh_r",    "calf_r",     "foot_r" };
}

TEST_CASE( "A model plays clips of other files, on its own skeleton: arms where they point there, a stride as long as "
           "its legs" )
{
    // Mixamo's file with no skin: a T, twice as tall; the left arm brought
    // straight ahead, the hips half a meter on.
    AnimationFixture f;
    const quat ahead = glm::angleAxis( -glm::half_pi<f32>(), vec3( 0, 1, 0 ) );
    const string wave =
        RigGlb( Body( cMixamo, vec3( 1, 0, 0 ), 2.0f ),
                RigClip{ .mName = "mixamo.com", .mTurns = { { 3, ahead } }, .mTravel = vec3( 0, 0, 1.0f ) }, false );
    f.mFiles["clips/wave.glb"] = wave;
    // Its own: an A, with Unreal's names.
    const string body = RigGlb( Body( cUnreal, glm::normalize( vec3( 1, -1, 0 ) ), 1.0f ) );
    const AssetId model = f.ImportModel(
        "models/body.glb", body,
        R"({ "clips_from": [ { "asset": "0123456789abcdef0123456789abcdef", "path": "clips/wave.glb" } ] })" );
    CHECK( ClipNames( f.mFiles.at( ImportedPath( model, cClipsKind ).String() ) ) ==
           vector<string>{ "stand", "wave" } );

    const AssetId graph = f.Graph( "wave.anim", R"({ "states": { "wave": { "clip": "wave", "loop": false } } })" );
    Scene scene;
    const Entity entity = AnimationFixture::Animated( scene, model, graph );
    World world( f.mApp, std::move( scene ) );
    f.Settle( world );
    f.Steps( world, 90 );
    const AnimationWorld& animation = world.Get<AnimationWorld>();
    const auto at = [&]( string_view joint ) { return vec3( ( *animation.TryJoint( entity, joint ) )[3] ); };
    // Straight ahead, though it rests down and out; the other out to the
    // side, as the T has it.
    const vec3 left = glm::normalize( at( "hand_l" ) - at( "upperarm_l" ) );
    CHECK( glm::distance( left, vec3( 0, 0, 1 ) ) < 0.02f );
    const vec3 right = glm::normalize( at( "hand_r" ) - at( "upperarm_r" ) );
    CHECK( glm::distance( right, vec3( -1, 0, 0 ) ) < 0.02f );
    // Its own arm's length, half the travel for legs half as long.
    CHECK( glm::distance( at( "hand_l" ), at( "upperarm_l" ) ) == doctest::Approx( 0.6f ).epsilon( 0.01 ) );
    CHECK( at( "pelvis" ).z == doctest::Approx( 0.5f ).epsilon( 0.02 ) );
    CHECK( at( "pelvis" ).y == doctest::Approx( 1.0f ).epsilon( 0.01 ) );
    CHECK( glm::normalize( at( "foot_l" ) - at( "thigh_l" ) ).y < -0.999f );
}

TEST_CASE( "A clip that ends where it began keeps its hips' sway: only what goes somewhere is root motion" )
{
    AnimationFixture f;
    const auto pelvisOf = [&]( string_view name, f32 travel ) {
        const string body =
            RigGlb( Body( cUnreal, vec3( 1, 0, 0 ), 1.0f ), RigClip{ .mTravel = vec3( travel, 0, 0 ) } );
        const AssetId model = f.ImportModel( format( "models/{}.glb", name ), body, R"({ "root_motion": "pelvis" })" );
        const AssetId graph = f.Graph( format( "anims/{}.anim", name ),
                                       R"({ "states": { "stand": { "clip": "stand", "loop": false } } })" );
        Scene scene;
        const Entity entity = AnimationFixture::Animated( scene, model, graph );
        World world( f.mApp, std::move( scene ) );
        f.Settle( world );
        f.Steps( world, 90 );
        return ( *world.Get<AnimationWorld>().TryJoint( entity, "pelvis" ) )[3].x;
    };
    CHECK( pelvisOf( "sways", 0.04f ) == doctest::Approx( 0.04f ).epsilon( 0.05 ) );
    CHECK( abs( pelvisOf( "walks", 0.8f ) ) < 0.01f );
}

TEST_CASE( "A model is imported again when a file its clips come from changes, wherever that file is now" )
{
    hmap<string, string> files{ { "models/body.glb", RigGlb( Body( cUnreal, vec3( 1, 0, 0 ), 1.0f ) ) },
                                { "clips/wave.glb", RigGlb( Body( cMixamo, vec3( 1, 0, 0 ), 2.0f ),
                                                            RigClip{ .mName = "wave" }, false ) } };
    ProjectAssets project( ProjectFiles::InMemory( files ), Importers(), cEngineFileExtensions );
    for ( Importer& importer : ModelImporters( project.GetCatalog() ) )
        project.AddImporter( std::move( importer ) );
    REQUIRE( project.TryRefresh() );
    const AssetPath body = *AssetPath::TryFrom( "models/body.glb" );
    const AssetId bodyId = *project.GetCatalog().TryIdOf( body );
    const auto clips = [&] { return ClipNames( files.at( ImportedPath( bodyId, cClipsKind ).String() ) ); };
    CHECK( clips() == vector<string>{ "stand" } );

    // By its id: where the settings have it has long been left.
    ImportFile settings{ .mId = bodyId };
    settings.mSettings = *Json::TryParse(
        format( R"({{ "clips_from": [ {{ "asset": "{}", "path": "old/place.glb" }} ] }})",
                project.GetCatalog().TryIdOf( *AssetPath::TryFrom( "clips/wave.glb" ) )->ToString() ) );
    files["models/body.glb.import"] = WriteImportFile( settings );
    const auto namedMaybe = project.TryRefresh();
    REQUIRE( namedMaybe );
    CHECK( namedMaybe->mErrors.empty() );
    CHECK( clips() == vector<string>{ "stand", "wave" } );

    files["clips/wave.glb"] = RigGlb( Body( cMixamo, vec3( 1, 0, 0 ), 2.0f ), RigClip{ .mName = "salute" }, false );
    const auto changedMaybe = project.TryRefresh();
    REQUIRE( changedMaybe );
    CHECK( ranges::contains( changedMaybe->mImported, body ) );
    CHECK( clips() == vector<string>{ "stand", "salute" } );
}

TEST_CASE( "Clips of a file with no body in common are refused, the joints of both named" )
{
    AnimationFixture f;
    f.mFiles["clips/crane.glb"] = RigGlb( { { "Boom", -1, vec3( 0 ) }, { "Hook", 0, vec3( 0, 1, 0 ) } }, {}, false );
    const string error = f.ErrorOfModel(
        "models/body.glb", RigGlb( Body( cUnreal, vec3( 1, 0, 0 ), 1.0f ) ),
        R"({ "clips_from": [ { "asset": "0123456789abcdef0123456789abcdef", "path": "clips/crane.glb" } ] })" );
    CAPTURE( error );
    CHECK( error.starts_with( "models/body.glb: settings.clips_from: clips/crane.glb: its skeleton has "
                              "no body in common with this one (its joints: ROOT, Boom, Hook, skin; this one's: "
                              "ROOT, pelvis, " ) );
}
#endif
