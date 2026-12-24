// What a player sets for themselves: the settings by name, the keys bound
// again, the file they are kept in, and scripts' `settings`.
#include "bubble/audio/audio.hpp"
#include "bubble/game/player_settings.hpp"
#include "bubble/input/input.hpp"
#include "log_watch.hpp"
#include "scripts/script_world.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
ActionMap Project()
{
    ActionMap actions;
    actions.Bind( "move_x", Key::D )
        .Bind( "move_x", Key::A, -1.0f )
        .Bind( "move_x", GamepadAxis::LeftX )
        .Bind( "jump", Key::Space )
        .Bind( "jump", GamepadButton::South )
        .Bind( "fire", MouseButton::Left )
        .Bind( "fire", GamepadButton::West )
        .Bind( "look_x", MouseAxis::X, 0.5f );
    return actions;
}

PlayerSettings Settings()
{
    PlayerSettings settings;
    settings.SetProjectActions( Project() );
    return settings;
}

ActionInput InputOf( const PlayerSettings& settings, string_view action, size_t at )
{
    const ActionMap& actions = settings.GetActions();
    return actions.List()[*actions.TryIndexOf( *Name::TryFrom( action ) )].mBindings.at( at ).mInput;
}
}

TEST_CASE( "A setting takes its own type, a number kept in its range, a text among its choices" )
{
    PlayerSettings settings;
    CHECK( settings.Flag( "vsync" ) );
    CHECK( settings.Choice( "shadows" ) == "high" );
    const u64 changes = settings.Changes();
    CHECK( settings.TrySet( "vsync", true ) );
    CHECK( settings.Changes() == changes );
    CHECK( settings.TrySet( "vsync", false ) );
    CHECK( settings.Changes() > changes );
    CHECK_FALSE( settings.Flag( "vsync" ) );
    CHECK( settings.TrySet( "volume_music", 7.0f ) );
    CHECK( settings.Number( "volume_music" ) == 1.0f );
    CHECK( settings.TrySet( "shadows", "low"s ) );

    CHECK( settings.TrySet( "shadows", "great"s ).error() == "shadows is one of off, low, medium, high, not great" );
    CHECK( settings.TrySet( "vsync", 1.0f ).error() == "vsync is true or false, not a number" );
    CHECK( settings.TrySet( "render_scale", true ).error() == "render_scale is a number from 0.5 to 1.5, not a flag" );
    CHECK( settings.TrySet( "volume", 1.0f )
               .error()
               .starts_with( "no setting \"volume\" (settings: language, fullscreen, " ) );
    CHECK_THROWS_AS( (void)settings.Flag( "shadows" ), logic_error );

    settings.Reset();
    CHECK( settings.Flag( "vsync" ) );
    CHECK( settings.Choice( "shadows" ) == "high" );
}

TEST_CASE( "An action is bound to the next key pressed, and who had the key gets the old one" )
{
    PlayerSettings settings = Settings();
    CHECK_FALSE( settings.Take( KeyDown{ .mKey = Key::F } ) );
    REQUIRE( settings.TryStartRebind( "jump", 0 ) );
    CHECK( settings.Rebinding() );
    // The key held since before, and what goes up, are not it.
    CHECK( settings.Take( KeyDown{ .mKey = Key::Enter, .mRepeat = true } ) );
    CHECK_FALSE( settings.Take( KeyUp{ .mKey = Key::Enter } ) );
    CHECK( settings.Rebinding() );
    CHECK( settings.Take( KeyDown{ .mKey = Key::D } ) );
    CHECK_FALSE( settings.Rebinding() );
    CHECK( InputOf( settings, "jump", 0 ) == ActionInput( Key::D ) );
    CHECK( InputOf( settings, "move_x", 0 ) == ActionInput( Key::Space ) );
    CHECK( settings.GetActions().List()[0].mBindings[1].mScale == -1.0f );

    // A mouse's button is as good as a key; a gamepad's is another hand's.
    REQUIRE( settings.TryStartRebind( "jump", 0 ) );
    CHECK( settings.Take( MouseDown{ .mButton = MouseButton::Right } ) );
    CHECK( InputOf( settings, "jump", 0 ) == ActionInput( MouseButton::Right ) );
    REQUIRE( settings.TryStartRebind( "jump", 1 ) );
    CHECK( settings.Take( GamepadButtonDown{ .mGamepad = 1, .mButton = GamepadButton::West } ) );
    CHECK( InputOf( settings, "jump", 1 ) == ActionInput( GamepadButton::West ) );
    CHECK( InputOf( settings, "fire", 1 ) == ActionInput( GamepadButton::South ) );

    settings.ResetBindings();
    CHECK( InputOf( settings, "jump", 0 ) == ActionInput( Key::Space ) );
}

TEST_CASE( "Escape, or a press of the other kind, leaves the binding as it was" )
{
    PlayerSettings settings = Settings();
    REQUIRE( settings.TryStartRebind( "jump", 0 ) );
    CHECK( settings.Take( KeyDown{ .mKey = Key::Escape } ) );
    CHECK_FALSE( settings.Rebinding() );
    REQUIRE( settings.TryStartRebind( "jump", 0 ) );
    CHECK( settings.Take( GamepadButtonDown{ .mGamepad = 1, .mButton = GamepadButton::East } ) );
    CHECK_FALSE( settings.Rebinding() );
    REQUIRE( settings.TryStartRebind( "jump", 1 ) );
    CHECK( settings.Take( KeyDown{ .mKey = Key::F } ) );
    CHECK_FALSE( settings.Rebinding() );
    CHECK( settings.GetActions().List()[1].mBindings == Project().List()[1].mBindings );

    CHECK( settings.TryStartRebind( "move_x", 2 ).error() ==
           "move_x's binding 3 is an axis or a touch area: only keys and buttons are bound again" );
    CHECK( settings.TryStartRebind( "jump", 2 ).error() == "jump has 2 bindings, no number 3" );
    CHECK( settings.TryStartRebind( "fly", 0 ).error() == "no action \"fly\" (actions: move_x, jump, fire, look_x)" );
}

TEST_CASE( "The settings are written as what differs, and read back" )
{
    PlayerSettings settings = Settings();
    CHECK( settings.Write() == "{ \"version\": 1 }\n" );
    REQUIRE( settings.TrySet( "render_scale", 0.7f ) );
    REQUIRE( settings.TrySet( "shadows", "medium"s ) );
    REQUIRE( settings.TryStartRebind( "move_x", 1 ) );
    REQUIRE( settings.Take( KeyDown{ .mKey = Key::Left } ) );
    const string text = settings.Write();
    CAPTURE( text );
    CHECK( text.find( "\"render_scale\": 0.7," ) != string::npos );
    CHECK( text.find( "\"jump\"" ) == string::npos );

    PlayerSettings again = Settings();
    CHECK( again.Read( text ).empty() );
    CHECK( again.Number( "render_scale" ) == 0.7f );
    CHECK( again.Choice( "shadows" ) == "medium" );
    CHECK( again.GetActions().List()[0].mBindings == settings.GetActions().List()[0].mBindings );
    CHECK( again.Write() == text );
}

TEST_CASE( "What a settings file has wrong is said, and the rest is taken" )
{
    PlayerSettings settings = Settings();
    const vector<string> problems = settings.Read( R"({ "version": 1, "vsync": false,
"shadows": "great",
"glitter": 1,
"actions": { "jump": [ { "key": "f" } ],
"fly": [],
"fire": [ { "key": "spce" }, { "gamepad_button": "west" } ],
"look_x": [ { "mouse_axis": "x", "scale": 2 } ] } })" );
    REQUIRE( problems.size() == 5 );
    CHECK( problems[0] == "2:12: shadows is one of off, low, medium, high, not great" );
    CHECK( problems[1].starts_with( "3:12: no setting \"glitter\"" ) );
    CHECK( problems[2] == "4:22: actions.jump: the game binds it otherwise now" );
    CHECK( problems[3] == "5:8: actions.fly: the game has no such action" );
    CHECK( problems[4].ends_with( "actions.fire[0].key: no key spce" ) );
    CHECK_FALSE( settings.Flag( "vsync" ) );
    CHECK( settings.GetActions().List()[3].mBindings[0].mScale == 2.0f );
    CHECK( InputOf( settings, "jump", 0 ) == ActionInput( Key::Space ) );

    CHECK( settings.Read( "{" ).size() == 1 );
    CHECK( settings.Flag( "vsync" ) );
    CHECK( settings.Read( "{ \"version\": 9 }" ) == vector<string>{ "this engine reads settings of version 1" } );
}

TEST_CASE( "The input takes the player's keys and sensitivity while it is played" )
{
    PlayerSettings settings = Settings();
    Input input( Project() );
    const Name jump = *Name::TryFrom( "jump" );
    const Name look = *Name::TryFrom( "look_x" );
    REQUIRE( settings.TryStartRebind( "jump", 0 ) );
    REQUIRE( settings.Take( KeyDown{ .mKey = Key::F } ) );
    REQUIRE( settings.TrySet( "mouse_sensitivity", 2.0f ) );
    input.Handle( KeyDown{ .mKey = Key::Space } );
    ApplySettings( settings, input );
    // Pressed before, held by a key that is another's now.
    Actions actions = input.LatchStep();
    CHECK( actions.Pressed( jump ) );
    CHECK_FALSE( actions.Down( jump ) );
    input.Handle( KeyDown{ .mKey = Key::F } );
    input.Handle( MouseMove{ .mPosition = vec2( 0.0f ), .mDelta = vec2( 3.0f, 0.0f ) } );
    actions = input.LatchStep();
    CHECK( actions.Pressed( jump ) );
    CHECK( actions.Axis( look ) == doctest::Approx( 3.0f * 2.0f * 0.5f ) );

    ActionMap others;
    others.Bind( "swim", Key::S );
    CHECK_THROWS_AS( input.SetMap( others ), logic_error );
}

TEST_CASE( "Scripts read and set the settings, and bind keys again" )
{
    ScriptWorld scripts;
    const Scope<AudioDevice> audio = AudioDevice::Offline();
    const auto settings = CreateRef<PlayerSettings>( Settings() );
    REQUIRE( settings->TrySet( "volume_music", 0.5f ) );
    scripts.mApp.AddModule( PlayerSettingsModule( settings, *audio ) );
    const AssetId script = scripts.Write( "scripts/options.luau", R"(
        function on_start( self )
            record( tostring( settings.get( "vsync" ) ) .. " " .. tostring( settings.get( "volume_music" ) ) )
            settings.set( "vsync", false )
            settings.set( "volume_sfx", 0.25 )
            settings.set( "shadows", settings.choices( "shadows" )[2] )
            record( settings.get( "shadows" ) )
            for _, binding in settings.bindings( "jump" ) do
                record( binding.device .. " " .. binding.input .. " " .. tostring( binding.rebindable ) )
            end
            settings.rebind( "jump", 1 )
            record( tostring( settings.rebinding() ) )
        end
        function on_update( self, dt )
            if not settings.rebinding() then
                record( settings.bindings( "jump" )[1].input )
                settings.set( "shadows", "great" )
            end
        end
    )" );
    Scene scene;
    ScriptWorld::Add( scene, "options", script );
    {
        World world( scripts.mApp, std::move( scene ) );
        LogWatch log;
        scripts.Load( world );
        CHECK( scripts.TakeRecorded() ==
               vector<string>{ "true 0.5", "low", "keyboard space true", "gamepad south true", "true" } );
        CHECK_FALSE( settings->Flag( "vsync" ) );
        CHECK( settings->Number( "volume_sfx" ) == 0.25f );
        // The game's own mix is another matter.
        CHECK( audio->BusVolume( *Name::TryFrom( "sfx" ) ) == 1.0f );
        CHECK( settings->Take( KeyDown{ .mKey = Key::F } ) );
        world.Frame( 0.0 );
        CHECK( scripts.TakeRecorded() == vector<string>{ "f" } );
        CHECK( log.Saw( LogLevel::Error,
                        { "options.luau:17:", "settings.set: shadows is one of off, low, medium, high, not great" } ) );
        REQUIRE( settings->TryStartRebind( "jump", 0 ) );
    }
    // Another level is no menu waiting.
    World next( scripts.mApp, Scene() );
    CHECK_FALSE( settings->Rebinding() );
}
