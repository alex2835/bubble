// The game played by an agent: orders of input in time run through a game in
// the editor, values watched, the log told, moments kept and gone back to.
// No window and no GPU: a picture is who asked for it.
#include "bubble/audio/audio.hpp"
#include "bubble/editor/agent_play.hpp"
#include "bubble/editor/editor_project.hpp"
#include "bubble/editor/play_session.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/types/algorithm.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
constexpr string_view cProject = R"({
  "version": 1,
  "name": "agents",
  "start_level": { "path": "main.scene" },
  "actions": {
    "move": [ { "key": "d" }, { "key": "a", "scale": -1 } ],
    "jump": [ { "key": "space" } ],
    "fire": [ { "mouse_button": "left" } ],
    "look": [ { "mouse_axis": "x", "scale": 0.004 }, { "gamepad_axis": "right_x" } ],
    "drive": [ { "gamepad_axis": "left_y", "scale": -1 } ]
  }
})";

constexpr string_view cLevel = R"({
  "version": 1,
  "root": { "children": [
    { "name": "floor", "components": { "transform": { "position": [ 0, -0.5, 0 ] },
      "box_collider": { "size": [ 40, 1, 40 ] } } },
    { "name": "crate", "components": { "transform": { "position": [ 0, 3, 0 ] }, "box_collider": {},
      "rigid_body": {} } },
    { "name": "hero", "components": { "transform": { "position": [ 5, 0, 0 ] },
      "script": { "asset": { "asset": "00000000000000000000000000000003", "path": "hero.luau" } } },
      "children": [ { "name": "hand", "components": { "transform": { "position": [ 0, 1, 0 ] } } } ] },
    { "name": "eye", "components": { "transform": { "position": [ 0, 2, 9 ] }, "camera": {} } },
    { "name": "hud", "components": { "ui_canvas": {} }, "children": [
      { "name": "go", "components": { "ui_rect": { "width": "200", "height": "60" }, "ui_button": {},
        "ui_image": {},
        "script": { "asset": { "asset": "00000000000000000000000000000004", "path": "go.luau" } } } },
      { "name": "hidden", "components": { "ui_rect": { "visible": false }, "ui_button": {} } } ] }
  ] }
})";

constexpr string_view cHero = R"(local P = props { speed = 2 }
local L = locals { jumps = 0, turned = 0, driven = 0, shots = 0, bag = { stones = 3 } }
type Self = typeof( P ) & typeof( L ) & { entity: entity }

function on_fixed_update( self: Self, dt: number )
    self.entity.transform.position += vector.create( input.axis( "move" ) * self.speed * dt, 0, 0 )
    self.driven = input.axis( "drive" )
    if input.pressed( "jump" ) then
        self.jumps += 1
        print( "jump", self.jumps )
    end
    if input.pressed( "fire" ) then
        self.shots += 1
    end
end

function on_update( self: Self, dt: number )
    self.turned += input.axis( "look" )
end
)";

constexpr string_view cGo = R"(local L = locals { clicks = 0 }
type Self = typeof( L ) & { entity: entity }

function on_click( self: Self )
    self.clicks += 1
    if self.clicks == 2 then
        game.quit()
    end
end
)";

struct Fixture
{
    hmap<string, string> mFiles{ { "project.bubble", string( cProject ) },
                                 { "main.scene", string( cLevel ) },
                                 { "hero.luau", string( cHero ) },
                                 { "go.luau", string( cGo ) } };
    Scope<AudioDevice> mAudio = AudioDevice::Offline();
    Scope<EditorProject> mProject;
    // Where each picture was taken from: the game's camera, or beside.
    vector<opt<RenderCamera>> mEyes;
    Scope<AgentPlayer> mPlayer;

    Fixture()
    {
        const ProjectFiles files = ProjectFiles::InMemory( mFiles );
        auto projectMaybe =
            EditorProject::TryOpen( files, AssetRegistry::AtOnce( [files]( const AssetId& assetId, string_view kind ) {
                                        return files.TryRead( ImportedPath( assetId, kind ) );
                                    } ),
                                    *mAudio );
        REQUIRE_MESSAGE( projectMaybe, projectMaybe.error() );
        mProject = std::move( *projectMaybe );
        REQUIRE( mProject->TryOpenStartLevel() );
        mPlayer = CreateScope<AgentPlayer>( *mProject );
    }

    TakePlayPicture Pictures()
    {
        return [this]( World&, opt<RenderCamera> eyeMaybe ) -> expected<Rgba8Picture, string> {
            mEyes.push_back( eyeMaybe );
            return Rgba8Picture{ .mPixels = vector<u8>( 4, 255 ), .mSize = ivec2( 1 ) };
        };
    }

    expected<PlayReport, string> TryPlayed( string_view args )
    {
        const auto jsonMaybe = Json::TryParse( args );
        REQUIRE_MESSAGE( jsonMaybe, jsonMaybe.error() );
        const auto orderMaybe = TryPlayOrder( *jsonMaybe );
        if ( not orderMaybe )
            return unexpected( orderMaybe.error() );
        return mPlayer->TryPlay( *orderMaybe, Pictures() );
    }

    PlayReport Played( string_view args )
    {
        auto reportMaybe = TryPlayed( args );
        REQUIRE_MESSAGE( reportMaybe, reportMaybe.error() );
        return std::move( *reportMaybe );
    }

    // What was watched, at the end.
    static vector<string> Last( const PlayReport& report ) { return report.mSamples.back().mValues; }
};
}

TEST_CASE( "An agent plays: actions held in time, values watched, the log and pictures told, the game held between" )
{
    Fixture f;
    const PlayReport report = f.Played( R"({
        "seconds": 1, "every": 0.5, "pictures": 2,
        "input": [ { "at": 0.25, "for": 0.5, "action": "move" }, { "at": 0.5, "key": "space" },
                   { "at": 0.7, "action": "jump" } ],
        "watch": [ "/hero transform.position", "/hero/hand world_position", "/hero self.jumps",
                   "/hero self.bag.stones", "/nobody self", "/floor self.speed" ] })" );
    CHECK( report.mLevel == "main.scene" );
    CHECK( report.mPlayed == doctest::Approx( 1.0 ) );
    CHECK( report.mStopped == "" );
    REQUIRE( report.mSamples.size() == 3 );
    // Before the first step no script has begun.
    const string waits = "- its script has not started, or failed";
    CHECK( ( report.mSamples[0].mValues ==
             vector<string>{ "[5, 0, 0]", "[5, 1, 0]", waits, waits, "gone", "- no script runs on it" } ) );
    CHECK( report.mSamples[1].mValues[3] == "3" );
    // Two meters a second, for a quarter of one and then a half in all.
    CHECK( report.mSamples[1].mValues[0] == "[5.5, 0, 0]" );
    CHECK( Fixture::Last( report )[0] == "[6, 0, 0]" );
    CHECK( Fixture::Last( report )[1] == "[6, 1, 0]" );
    CHECK( Fixture::Last( report )[2] == "2" );
    REQUIRE( report.mSaid.size() == 2 );
    CHECK( report.mSaid[0].mText.find( "jump\t1" ) != string::npos );
    CHECK( report.mSaid[0].mAt == doctest::Approx( 0.5 ).epsilon( 0.05 ) );
    REQUIRE( report.mPictures.size() == 2 );
    CHECK( report.mPictures[0].mAt == doctest::Approx( 0.5 ) );
    CHECK( report.mPictures[1].mAt == doctest::Approx( 1.0 ) );
    CHECK_FALSE( f.mEyes[0] );

    // It stands between calls, and goes on from there.
    const auto playMaybe = f.mProject->TryPlaying();
    REQUIRE( playMaybe );
    CHECK( playMaybe->Held() );
    CHECK( playMaybe->GetWorld().Steps() == 60 );
    const PlayReport more = f.Played(
        R"({ "seconds": 0.5, "input": [ { "for": 0.5, "action": "move", "value": -1 } ], "watch": [ "/hero transform.position" ],
             "view": { "entity": "/hero", "from": [ 3, 1, 0 ] } })" );
    CHECK( more.mAge == doctest::Approx( 1.5 ) );
    CHECK( Fixture::Last( more )[0] == "[5, 0, 0]" );
    // From beside the hero, where it is now.
    REQUIRE( f.mEyes.back() );
    CHECK( glm::distance( vec3( f.mEyes.back()->mWorld[3] ), vec3( 8, 1, 0 ) ) < 1e-3f );
    CHECK( glm::distance( -vec3( f.mEyes.back()->mWorld[2] ), vec3( -1, 0, 0 ) ) < 1e-3f );

    // The player takes it over.
    REQUIRE( f.mProject->GetOperators().TryRun( f.mProject->GetWorkspace(), "play.pause", Json() ) );
    CHECK_FALSE( playMaybe->Held() );
    CHECK_FALSE( playMaybe->GetWorld().Paused() );
}

TEST_CASE( "An agent's action goes by whatever it is bound to: a key, a button, the mouse's move, a stick" )
{
    Fixture f;
    const PlayReport report = f.Played( R"({ "seconds": 1, "pictures": 0,
        "input": [ { "action": "look", "value": 1.5, "for": 0.4 }, { "at": 0.2, "action": "fire" },
                   { "at": 0.5, "action": "look", "value": -0.5 },
                   { "at": 0.6, "for": 1, "action": "drive", "value": 0.5 } ],
        "watch": [ "/hero self.turned", "/hero self.shots", "/hero self.driven" ] })" );
    CHECK( Fixture::Last( report )[0].starts_with( "1" ) );
    CHECK( abs( *TryParse<f64>( Fixture::Last( report )[0] ) - 1.0 ) < 1e-4 );
    CHECK( Fixture::Last( report )[1] == "1" );
    CHECK( abs( *TryParse<f64>( Fixture::Last( report )[2] ) - 0.5 ) < 1e-4 );
    // Held no longer once the call is over.
    CHECK( Fixture::Last( f.Played( R"({ "seconds": 0.1, "watch": [ "/hero self.driven" ] })" ) )[0] == "0" );
}

TEST_CASE( "The same orders play the same game: begun anew, and from a moment kept" )
{
    Fixture f;
    constexpr string_view watched = R"("watch": [ "/crate transform.position", "/hero self" ])";
    const auto order = [&]( string_view rest ) {
        return format( R"({{ "seconds": 1, "every": 0.1, "input": [ {{ "at": 0.3, "action": "jump" }} ], {}{} }})",
                       watched, rest );
    };
    const auto values = []( const PlayReport& report ) {
        vector<vector<string>> all;
        for ( const PlayReport::Sample& sample : report.mSamples )
            all.push_back( sample.mValues );
        return all;
    };
    const auto first = values( f.Played( order( R"(, "keep": "landed")" ) ) );
    CHECK( first.front()[0] == "[0, 3, 0]" );
    CHECK( first.back()[0] != first.front()[0] );
    CHECK( values( f.Played( order( R"(, "restart": true, "keep": "landed", "pictures": 5)" ) ) ) == first );

    const auto second = values( f.Played( order( "" ) ) );
    CHECK( second.back()[1].find( "jumps: 2" ) != string::npos );
    const PlayReport again = f.Played( order( R"(, "from": "landed")" ) );
    CHECK( values( again ) == second );
    CHECK( again.mAge == doctest::Approx( 2.0 ) );
    CHECK( f.TryPlayed( R"({ "from": "nowhere" })" ).error() ==
           "from: no moment is kept as nowhere (there are: landed)" );
    // The game stopped, or its script changed: played up to there all the
    // same.
    REQUIRE( f.mProject->GetOperators().TryRun( f.mProject->GetWorkspace(), "play.stop", Json() ) );
    CHECK( values( f.Played( order( R"(, "from": "landed")" ) ) ) == second );
    f.mFiles["hero.luau"].replace( f.mFiles["hero.luau"].find( "self.jumps += 1" ), 15, "self.jumps += 5" );
    CHECK( values( f.Played( order( R"(, "from": "landed")" ) ) ).back()[1].find( "jumps: 10" ) != string::npos );

    // What stood in the way back is gone: said, and no game left halfway.
    f.Played( R"({ "restart": true, "input": [ { "click": "/hud/go" } ], "keep": "clicked" })" );
    REQUIRE( f.mProject->GetOperators().TryRun( f.mProject->GetWorkspace(), "play.stop", Json() ) );
    REQUIRE( f.mProject->GetOperators().TryRun( f.mProject->GetWorkspace(), "entity.rename",
                                                *Json::TryParse( R"({ "entity": "/hud/go", "name": "gone" })" ) ) );
    CHECK( f.TryPlayed( R"({ "from": "clicked" })" )
               .error()
               .starts_with( "from: on the way back to clicked, input[0]: click: " ) );
    CHECK_FALSE( f.mProject->TryPlaying() );

    // Run by hand for a while, it cannot be played over.
    CHECK( f.TryPlayed( R"({ "seconds": 0.1 })" ) );
    f.mProject->TryPlaying()->SetHeld( false );
    f.mProject->TryPlaying()->Frame( 0.5 );
    CHECK( f.TryPlayed( R"({ "keep": "later" })" ).error().starts_with( "keep: this game ran by itself" ) );
    CHECK( f.TryPlayed( R"({ "keep": "later", "restart": true })" ) );
}

TEST_CASE( "An agent clicks the game's UI by an element's path or a place, and hears why it cannot" )
{
    Fixture f;
    const PlayReport report = f.Played(
        R"({ "seconds": 0.5, "input": [ { "at": 0.1, "click": "/hud/go" } ], "watch": [ "/hud/go self.clicks" ] })" );
    CHECK( Fixture::Last( report )[0] == "1" );
    const PlayReport hidden = f.Played( R"({ "seconds": 1, "input": [ { "at": 0.5, "click": "/hud/hidden" } ] })" );
    CHECK( hidden.mStopped == "input[0]: click: /hud/hidden is not on the screen now" );
    CHECK( hidden.mPlayed == doctest::Approx( 0.5 ) );
    CHECK( f.Played( R"({ "input": [ { "type": "hello" } ] })" ).mStopped ==
           "input[0]: type: no ui_input has the focus: click one first" );
    // The top left corner is the button: the second click quits.
    const PlayReport quit = f.Played( R"({ "input": [ { "click": [ 0.02, 0.02 ] } ] })" );
    CHECK( quit.mStopped == "the game asked to quit" );
    CHECK( quit.mPlayed < 0.2 );
}

TEST_CASE( "An order that makes no sense plays nothing and says what is wrong" )
{
    Fixture f;
    const auto wrong = [&]( string_view args ) { return f.TryPlayed( args ).error(); };
    CHECK( wrong( R"({ "second": 1 })" ) == "play: no second here (there are: restart, from, keep, seconds, input, "
                                            "watch, every, pictures, view, max_size)" );
    CHECK( wrong( R"({ "seconds": 100 })" ) == "seconds: 100: more than 0, at most 60" );
    CHECK( wrong( R"({ "input": [ { "action": "fly" } ] })" ) ==
           "input[0]: no action fly (actions: move, jump, fire, look, drive)" );
    CHECK( wrong( R"({ "input": [ { "at": 2, "action": "jump" } ] })" ) == "input[0]: at 2 is past the end, 1 s" );
    CHECK( wrong( R"({ "input": [ { "action": "jump", "value": 0.5 } ] })" ) ==
           "input[0]: nothing jump is bound to can make it 0.5" );
    CHECK( wrong( R"({ "input": [ { "action": "jump", "key": "w" } ] })" ) ==
           "input[0]: one of action, key, click and type expected" );
    CHECK( wrong( R"({ "input": [ { "key": "shift" } ] })" ).starts_with( "input[0].key: no key shift" ) );
    CHECK(
        wrong( R"({ "watch": [ "/hero sofa.x" ] })" ).starts_with( "watch: \"/hero sofa.x\": sofa is no component" ) );
    CHECK( wrong( R"({ "watch": [ "hero" ] })" ).starts_with( "watch: \"hero\": an entity's path" ) );
    CHECK( wrong( R"({ "pictures": 9 })" ) == "pictures: 9: 0 to 8, or a list of times" );
    CHECK( wrong( R"({ "from": "there" })" ) == "from: no moment is kept as there (none is)" );
    CHECK_FALSE( f.mProject->TryPlaying() );
}

TEST_CASE( "The play tool answers with what happened in words, then the pictures" )
{
    Fixture f;
    const McpTool tool = PlayTool( *f.mProject, [&]( i32 longest ) {
        CHECK( longest == 320 );
        return f.Pictures();
    } );
    CHECK( tool.mInputSchema.TryFind( "properties" )->TryFind( "input" ) );
    const auto contentMaybe = tool.mTryCall( *Json::TryParse(
        R"({ "seconds": 0.5, "max_size": 320, "keep": "here", "every": 0.25, "pictures": [ 0.1, 0.5 ],
             "input": [ { "action": "jump" } ], "watch": [ "/hero self.jumps" ] })" ) );
    REQUIRE_MESSAGE( contentMaybe, contentMaybe.error() );
    REQUIRE( contentMaybe->size() == 5 );
    const string text = *contentMaybe->front().TryFind( "text" )->TryAs<string>();
    CHECK( text.starts_with( "Played 0.50 s of main.scene; the game stands at 0.50 s.\nKept as here: " ) );
    CHECK(
        text.find( "time | /hero self.jumps\n0.00 | - its script has not started, or failed\n0.25 | 1\n0.50 | 1\n" ) !=
        string::npos );
    CHECK( text.find( "jump\t1" ) != string::npos );
    CHECK( *( *contentMaybe )[1].TryFind( "text" )->TryAs<string>() == "at 0.10 s:" );
    CHECK( *( *contentMaybe )[2].TryFind( "mimeType" )->TryAs<string>() == "image/png" );
}
