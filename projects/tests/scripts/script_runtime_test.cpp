// Script files, their instances, coroutines, events and hot reload - the
// scripting model of the architecture doc, without a World yet.
#include "scripts/script_fixture.hpp"

using namespace bubble;
using namespace bubble::test;

TEST_CASE( "A file's callbacks are found and self holds its props" )
{
    Scripts scripts;
    const auto player = scripts.Load( "player.luau", R"(
props {
    speed       = 40,
    jump_height = prop( 10, { min = 0, max = 30 } ),
    patrol      = { vector.create( 0, 0, 0 ) },
}
local TIME_TO_APEX = 0.5

function on_start( self )
    self.rise_gravity = 2 * self.jump_height / TIME_TO_APEX ^ 2
end

function on_hit( self )
    table.insert( self.patrol, vector.create( 1, 0, 0 ) )
end
)" );
    CHECK( scripts.mRuntime.Has( player, OnStart ) );
    CHECK_FALSE( scripts.mRuntime.Has( player, OnUpdate ) );

    const auto a = scripts.Make( player, "/a" );
    const auto b = scripts.Make( player, "/b" );
    REQUIRE( scripts.Call( a, OnStart ) );
    CHECK( scripts.Number( a, "rise_gravity" ) == 80 );
    CHECK( scripts.Number( a, "speed" ) == 40 );
    // A missing callback is not called and is no error.
    CHECK( scripts.Call( a, OnUpdate ) );

    // Each instance has its own copy of a table prop.
    REQUIRE( scripts.Call( a, OnHit ) );
    CHECK( LuaTable( scripts.Field( a, "patrol" ) ).Length() == 2 );
    CHECK( LuaTable( scripts.Field( b, "patrol" ) ).Length() == 1 );
}

TEST_CASE( "Overrides lay over the defaults and must match them" )
{
    Scripts scripts;
    const auto player = scripts.Load( "player.luau", "props { speed = 40, jump_height = 10 }" );

    auto fastMaybe = scripts.TryMakeWith( player, "{ speed = 80 }" );
    REQUIRE( fastMaybe );
    CHECK( scripts.Number( *fastMaybe, "speed" ) == 80 );
    CHECK( scripts.Number( *fastMaybe, "jump_height" ) == 10 );

    auto misspeltMaybe = scripts.TryMakeWith( player, "{ speeed = 80 }" );
    REQUIRE_FALSE( misspeltMaybe );
    CHECK( misspeltMaybe.error() == "/player: \"speeed\" is not a prop of player.luau (props: jump_height, speed)" );

    auto wrongTypeMaybe = scripts.TryMakeWith( player, "{ speed = 'fast' }" );
    REQUIRE_FALSE( wrongTypeMaybe );
    CHECK( wrongTypeMaybe.error() == "/player: prop speed is a number in player.luau, the override is a string" );
    CHECK( lua_gettop( scripts.L() ) == 0 );
}

TEST_CASE( "Locals are each instance's own state, which the scene cannot set" )
{
    Scripts scripts;
    const auto gun = scripts.Load( "gun.luau", R"(
props { reload_time = 2 }
locals { l_reload = 0, l_shots = {} }

function on_hit( self )
    self.l_reload = self.reload_time
    table.insert( self.l_shots, self.l_reload )
end
)" );
    const auto a = scripts.Make( gun, "/a" );
    const auto b = scripts.Make( gun, "/b" );
    REQUIRE( scripts.Call( a, OnHit ) );
    CHECK( scripts.Number( a, "l_reload" ) == 2 );
    CHECK( scripts.Number( b, "l_reload" ) == 0 );
    CHECK( LuaTable( scripts.Field( a, "l_shots" ) ).Length() == 1 );
    CHECK( LuaTable( scripts.Field( b, "l_shots" ) ).Length() == 0 );
    // Not a setting: the props leave it out and the scene cannot set it.
    CHECK( scripts.mRuntime.Props( gun ).RawGet( "l_reload" ).IsNil() );
    auto overriddenMaybe = scripts.TryMakeWith( gun, "{ l_reload = 5 }" );
    REQUIRE_FALSE( overriddenMaybe );
    CHECK( overriddenMaybe.error() ==
           "/player: \"l_reload\" is a local of gun.luau: it starts the same in every instance, the scene cannot "
           "set it" );
    CHECK( lua_gettop( scripts.L() ) == 0 );
}

TEST_CASE( "locals is declared once, with names of its own" )
{
    Scripts scripts;
    CHECK( scripts.LoadError( "a.luau", "locals { a = 1 }\nlocals { b = 2 }" )
               .find( "locals is declared once, at the top of the file" ) != string::npos );
    CHECK( scripts.LoadError( "b.luau", "props { speed = 1 }\nlocals { speed = 0 }" )
               .find( "b.luau: speed is both a prop and a local; self has one of each name" ) != string::npos );
    CHECK( scripts.LoadError( "c.luau", "locals { entity = 1 }" ).find( "a local cannot be called 'entity'" ) !=
           string::npos );
}

TEST_CASE( "Props that a scene file could not hold are refused on load" )
{
    Scripts scripts;
    CHECK( scripts.LoadError( "a.luau", "props { entity = 1 }" ).find( "cannot be called 'entity'" ) != string::npos );
    // Import refuses a default that is not data before anything runs.
    const auto importedMaybe = scripts.TryWrite( "b.luau", "props { hit = function() end }" );
    REQUIRE_FALSE( importedMaybe );
    CHECK( importedMaybe.error().find( "b.luau:1: props: hit: a literal the inspector can show" ) != string::npos );
    CHECK( scripts.LoadError( "c.luau", "props { a = 1 }\nprops { b = 2 }" ).find( "declared once" ) != string::npos );
    CHECK( scripts.LoadError( "d.luau", "on_update = 5" ).find( "on_update is a number, not a function" ) !=
           string::npos );
}

TEST_CASE( "A file's globals are declared at its top; a new one later is an error" )
{
    Scripts scripts;
    LogWatch log;
    const auto counter = scripts.Load( "counter.luau", R"(
count = 0
function on_update( self, dt )
    count = count + 1
    self.count = count
end
function on_hit( self )
    score = 1
end
)" );
    const auto a = scripts.Make( counter );
    REQUIRE( scripts.Call( a, OnUpdate ) );
    REQUIRE( scripts.Call( a, OnUpdate ) );
    CHECK( scripts.Number( a, "count" ) == 2 );

    CHECK_FALSE( scripts.Call( a, OnHit ) );
    CHECK_FALSE( scripts.mRuntime.Enabled( a ) );
    CHECK( log.Saw( LogLevel::Error, { "/player", "undeclared global 'score'" } ) );
}

TEST_CASE( "Each instance keeps its own state in self" )
{
    Scripts scripts;
    const auto gun = scripts.Load( "gun.luau", R"(
props { reload_time = 2 }

function on_start( self )
    self.reload_progress = 0
end

function on_update( self, dt )
    if self.reload_progress > 0 then
        self.reload_progress -= dt
    end
end

function on_hit( self )
    self.reload_progress = self.reload_time
end
)" );
    const auto a = scripts.Make( gun, "/a" );
    const auto b = scripts.Make( gun, "/b" );
    for ( const auto handle : { a, b } )
        REQUIRE( scripts.Call( handle, OnStart ) );

    REQUIRE( scripts.Call( a, OnHit ) );
    for ( const auto handle : { a, b } )
        REQUIRE( scripts.mRuntime.Call( handle, OnUpdate, 0.5 ) );

    CHECK( scripts.Number( a, "reload_progress" ) == 1.5 );
    // Never hit: its reload never started.
    CHECK( scripts.Number( b, "reload_progress" ) == 0 );
}

TEST_CASE( "A failing instance is logged and switched off; the others go on" )
{
    Scripts scripts;
    LogWatch log;
    const auto unit = scripts.Load( "unit.luau", R"(
props { fragile = false }
function on_update( self, dt )
    if self.fragile then
        error( "broke" )
    end
    self.ticks = ( self.ticks or 0 ) + 1
end
)" );
    auto weakMaybe = scripts.TryMakeWith( unit, "{ fragile = true }", "/weak" );
    REQUIRE( weakMaybe );
    const auto strong = scripts.Make( unit, "/strong" );

    CHECK_FALSE( scripts.mRuntime.Call( *weakMaybe, OnUpdate, 0.016 ) );
    CHECK( scripts.mRuntime.Call( strong, OnUpdate, 0.016 ) );
    CHECK( lua_gettop( scripts.L() ) == 0 );

    CHECK_FALSE( scripts.mRuntime.Enabled( *weakMaybe ) );
    CHECK( scripts.mRuntime.Enabled( strong ) );
    CHECK( log.Saw( LogLevel::Error, { "/weak", "unit.luau:5: broke", "on_update" } ) );
    // Switched off: no call, no error.
    CHECK( scripts.mRuntime.Call( *weakMaybe, OnUpdate, 0.016 ) );
    CHECK( lua_gettop( scripts.L() ) == 0 );
}

TEST_CASE( "A destroyed instance's handle finds nothing, even once its slot is reused" )
{
    Scripts scripts;
    const auto unit = scripts.Load( "unit.luau", "props { hp = 3 }" );
    const auto first = scripts.Make( unit, "/first" );
    scripts.mRuntime.Destroy( first );
    // The freed slot goes to the next instance; the old handle stays dead.
    const auto second = scripts.Make( unit, "/second" );
    CHECK( second.mIndex == first.mIndex );
    CHECK_FALSE( scripts.mRuntime.Alive( first ) );
    CHECK( scripts.mRuntime.Alive( second ) );

    // A call through it does nothing and says so; nothing is logged, the
    // entity is just gone.
    LogWatch log;
    CHECK_FALSE( scripts.mRuntime.Call( first, OnUpdate, 1.0 ) );
    CHECK( log.Entries().empty() );
    CHECK( lua_gettop( scripts.L() ) == 0 );
    CHECK( scripts.mRuntime.Self( first ).IsNil() );
    // Destroying twice is harmless.
    scripts.mRuntime.Destroy( first );
    CHECK( scripts.mRuntime.Alive( second ) );
}

TEST_CASE( "An instance can be destroyed from inside its own callback" )
{
    Scripts scripts;
    const auto unit = scripts.Load( "unit.luau", R"(
function on_start( self )
    on( "ping", function( self ) record( "pong" ) end )
    start( function()
        wait( 1 )
        record( "woke up" )
    end )
end
function on_hit( self )
    destroy()
    -- self and the running function stay until it returns.
    self.after = true
    record( "still running" )
end
)" );
    scripts.mDoomedHandle = scripts.Make( unit );
    REQUIRE( scripts.Call( scripts.mDoomedHandle, OnStart ) );
    REQUIRE( scripts.Call( scripts.mDoomedHandle, OnHit ) );
    CHECK( scripts.mRecorded == vector<string>{ "still running" } );
    CHECK_FALSE( scripts.mRuntime.Alive( scripts.mDoomedHandle ) );

    // Its subscription and coroutine went with it.
    scripts.mRuntime.Emit( "ping" );
    scripts.mRuntime.Tick( 2 );
    CHECK( scripts.mRecorded == vector<string>{ "still running" } );
}

TEST_CASE( "A coroutine whose wait_until destroys its instance goes no further" )
{
    Scripts scripts;
    const auto unit = scripts.Load( "unit.luau", R"(
function on_start( self )
    start( function()
        wait_until( function()
            destroy()
            return true
        end )
        record( "went on" )
    end )
end
)" );
    scripts.mDoomedHandle = scripts.Make( unit );
    REQUIRE( scripts.Call( scripts.mDoomedHandle, OnStart ) );
    scripts.mRuntime.Tick( 1 );
    CHECK_FALSE( scripts.mRuntime.Alive( scripts.mDoomedHandle ) );
    CHECK( scripts.mRecorded.empty() );
}

TEST_CASE( "A tween tells its function how far along it is, the whole way last, and then goes on" )
{
    Scripts scripts;
    const auto unit = scripts.Load( "unit.luau", R"(
function on_start( self )
    start( function()
        tween( 1, function( share ) record( string.format( "%.3f", share ) ) end, "linear" )
        record( "then" )
        tween( 1, function( share ) record( string.format( "%.3f", share ) ) end )
        tween( 0, function( share ) record( "at once " .. share ) end, "back" )
    end )
end
)" );
    REQUIRE( scripts.Call( scripts.Make( unit ), OnStart ) );
    CHECK( scripts.mRecorded.empty() );
    for ( int i = 0; i < 3; ++i )
        scripts.mRuntime.Tick( 0.375f );
    CHECK( scripts.mRecorded == vector<string>{ "0.375", "0.750", "1.000", "then" } );
    scripts.mRecorded.clear();
    // Slow at both ends when nothing is said.
    for ( int i = 0; i < 5; ++i )
        scripts.mRuntime.Tick( 0.25f );
    CHECK( scripts.mRecorded == vector<string>{ "0.062", "0.500", "0.938", "1.000", "at once 1" } );
}

TEST_CASE( "Every ease starts at nothing and ends at the whole way" )
{
    for ( const char* ease : { "linear", "in", "out", "in_out", "back" } )
    {
        Scripts scripts;
        const auto unit = scripts.Load( "unit.luau", format( R"(
function on_start( self )
    start( function() tween( 1000, function( share ) self.share = share end, "{}" ) end )
end
)",
                                                             ease ) );
        const auto instance = scripts.Make( unit );
        REQUIRE( scripts.Call( instance, OnStart ) );
        CAPTURE( ease );
        scripts.mRuntime.Tick( 0.01f );
        CHECK( abs( scripts.Number( instance, "share" ) ) < 0.001 );
        scripts.mRuntime.Tick( 999.9f );
        CHECK( abs( scripts.Number( instance, "share" ) - 1 ) < 0.001 );
    }
}

TEST_CASE( "A tween outside a coroutine, of no time there is or by an ease there is not is an error" )
{
    const auto error = []( string_view body ) {
        Scripts scripts;
        LogWatch log;
        const auto unit = scripts.Load( "unit.luau", format( "function on_start( self )\n{}\nend", body ) );
        (void)scripts.Call( scripts.Make( unit ), OnStart );
        scripts.mRuntime.Tick( 1 );
        string text;
        for ( const LogEntry& entry : log.Entries() )
            text += entry.mText;
        return text;
    };
    CHECK( error( "tween( 1, print )" ).find( "tween works inside start( fn ), not in a callback" ) != string::npos );
    CHECK( error( "start( function() tween( 0/0, print ) end )" ).find( "tween takes a number of seconds" ) !=
           string::npos );
    CHECK( error( "start( function() tween( 1, print, \"soft\" ) end )" )
               .find( "tween: no ease soft (linear, in, out, in_out, back)" ) != string::npos );
    // One its function makes switches the script off, as any other.
    CHECK( error( "start( function() tween( 1, function() error( \"oh\" ) end ) end )" ).find( "oh" ) != string::npos );
}

TEST_CASE( "A misspelt callback is pointed out" )
{
    Scripts scripts;
    LogWatch log;
    scripts.Load( "typo.luau", "function on_updat( self, dt ) end" );
    CHECK( log.Saw( LogLevel::Warning, { "typo.luau", "on_updat is not a callback", "on_update" } ) );
}

TEST_CASE( "A changed file swaps the functions of every instance and keeps self" )
{
    Scripts scripts;
    const auto door = scripts.Load( "door.luau", R"(
props { speed = 1 }
locals { l_open = 0 }
function on_update( self, dt )
    self.version = 1
    self.calls = ( self.calls or 0 ) + 1
    self.l_open = 7
end
function on_hit( self )
    error( "not yet" )
end
)" );
    const auto a = scripts.Make( door );
    REQUIRE( scripts.Call( a, OnUpdate ) );
    CHECK_FALSE( scripts.Call( a, OnHit ) );
    CHECK_FALSE( scripts.mRuntime.Enabled( a ) );

    REQUIRE( scripts.TryChange( "door.luau", R"(
props { speed = 1, armor = 5 }
locals { l_open = 0, l_lock = 3 }
function on_update( self, dt )
    self.version = 2
    self.calls = ( self.calls or 0 ) + 1
end
)" ) );
    CHECK( scripts.mRuntime.Enabled( a ) );
    REQUIRE( scripts.Call( a, OnUpdate ) );
    CHECK( scripts.Number( a, "version" ) == 2 );
    CHECK( scripts.Number( a, "calls" ) == 2 );
    CHECK( scripts.Number( a, "armor" ) == 5 );
    // A local keeps what the instance made of it; a new one starts.
    CHECK( scripts.Number( a, "l_open" ) == 7 );
    CHECK( scripts.Number( a, "l_lock" ) == 3 );
    CHECK_FALSE( scripts.mRuntime.Has( door, OnHit ) );

    // A file that fails as it runs leaves the old one working, and says so.
    LogWatch log;
    REQUIRE( scripts.TryChange( "door.luau", "error( 'half-saved' )" ) );
    CHECK( log.Saw( LogLevel::Error, { "door.luau:1: half-saved" } ) );
    REQUIRE( scripts.Call( a, OnUpdate ) );
    CHECK( scripts.Number( a, "calls" ) == 3 );

    // One that does not compile never reaches the runtime: the registry
    // keeps the version it had.
    CHECK_FALSE( scripts.TryChange( "door.luau", "function on_update( self" ) );
    REQUIRE( scripts.Call( a, OnUpdate ) );
    CHECK( scripts.Number( a, "calls" ) == 4 );
}

TEST_CASE( "Unloading a file destroys its instances" )
{
    Scripts scripts;
    const auto door = scripts.Load( "door.luau", "props { open = false }" );
    const auto a = scripts.Make( door );
    scripts.mRuntime.Unload( door );
    CHECK_FALSE( scripts.mRuntime.Alive( a ) );
    CHECK_FALSE( scripts.mRuntime.TryCreate( door, "/late" ).has_value() );
    // Loading it again runs it anew, as a new script.
    const auto againMaybe = scripts.mRuntime.TryLoad( "door.luau" );
    REQUIRE( againMaybe );
    CHECK( *againMaybe != door );
}

TEST_CASE( "The runtime runs what the registry holds, each file once" )
{
    Scripts scripts;
    const auto door = scripts.Load( "door.luau", "record( 'ran' )" );
    // The same path is the same script; the file does not run again.
    CHECK( scripts.mRuntime.TryLoad( "door.luau" ) == door );
    CHECK( scripts.mRecorded == vector<string>{ "ran" } );

    // A file the registry has not loaded is an error, not a read from disk.
    scripts.mFiles["late.luau"] = "props {}";
    auto lateMaybe = scripts.mRuntime.TryLoad( "late.luau" );
    REQUIRE_FALSE( lateMaybe );
    CHECK( lateMaybe.error().mMessage == "late.luau is not loaded" );
}

TEST_CASE( "Coroutines wait for time and for conditions" )
{
    Scripts scripts;
    const auto cutscene = scripts.Load( "cutscene.luau", R"(
function on_start( self )
    self.step = 0
    start( function( first )
        self.step = first
        wait( 1 )
        self.step = 2
        wait_until( function() return self.go end )
        self.step = 3
    end, 1 )
end
)" );
    const auto a = scripts.Make( cutscene );
    REQUIRE( scripts.Call( a, OnStart ) );
    CHECK( scripts.Number( a, "step" ) == 1 );
    scripts.mRuntime.Tick( 0.5f );
    CHECK( scripts.Number( a, "step" ) == 1 );
    scripts.mRuntime.Tick( 0.6f );
    CHECK( scripts.Number( a, "step" ) == 2 );
    scripts.mRuntime.Tick( 1 );
    CHECK( scripts.Number( a, "step" ) == 2 );
    scripts.Set( a, "go", true );
    scripts.mRuntime.Tick( 0 );
    CHECK( scripts.Number( a, "step" ) == 3 );
    CHECK( lua_gettop( scripts.L() ) == 0 );
}

TEST_CASE( "A coroutine's error switches its instance off; waiting outside one is an error" )
{
    Scripts scripts;
    LogWatch log;
    const auto bomb = scripts.Load( "bomb.luau", R"(
function on_start( self )
    start( function()
        wait( 0 )
        error( "boom" )
    end )
end
function on_update( self, dt )
    wait( 1 )
end
)" );
    const auto a = scripts.Make( bomb, "/bomb" );
    REQUIRE( scripts.Call( a, OnStart ) );
    scripts.mRuntime.Tick( 0.016f );
    CHECK_FALSE( scripts.mRuntime.Enabled( a ) );
    CHECK( log.Saw( LogLevel::Error, { "/bomb", "boom" } ) );

    const auto b = scripts.Make( bomb );
    CHECK_FALSE( scripts.Call( b, OnUpdate ) );
    CHECK( log.Saw( LogLevel::Error, { "wait works inside start" } ) );

    CHECK( scripts.LoadError( "top.luau", "start( function() end )" ).find( "in an entity's callbacks" ) !=
           string::npos );
}

TEST_CASE( "A change that does not compile keeps the code that ran, and leaves a fallen instance off" )
{
    Scripts scripts;
    LogWatch log;
    const auto walker = scripts.Load( "walker.luau", R"(
function on_update( self, dt )
    record( "old" )
    if self.fall then error( "tripped" ) end
end
)" );
    const auto a = scripts.Make( walker, "/walker" );
    scripts.Set( a, "fall", true );
    // A callback that fails is false to the caller, and the instance is off.
    CHECK_FALSE( scripts.Call( a, OnUpdate ) );
    CHECK_FALSE( scripts.mRuntime.Enabled( a ) );
    CHECK( log.Saw( LogLevel::Error, { "/walker", "tripped" } ) );

    // The file changed to something that does not compile: the import fails, the
    // run never happens, and the code the instance had stands.
    const auto brokenMaybe = scripts.TryChange( "walker.luau", "function on_update( self, dt ) record(" );
    REQUIRE_FALSE( brokenMaybe );
    CHECK( brokenMaybe.error().starts_with( "walker.luau" ) );
    // An instance switched off does nothing, and is still switched off.
    CHECK( scripts.Call( a, OnUpdate ) );
    CHECK( scripts.mRecorded == vector<string>{ "old" } );
    CHECK_FALSE( scripts.mRuntime.Enabled( a ) );
    // A new instance of the same script gets the old code, not the broken file.
    const auto b = scripts.Make( walker, "/b" );
    REQUIRE( scripts.Call( b, OnUpdate ) );
    CHECK( scripts.mRecorded == vector<string>{ "old", "old" } );

    // A change that does compile takes the new functions and brings the fallen
    // instance back on.
    REQUIRE( scripts.TryChange( "walker.luau", R"(
function on_update( self, dt )
    record( "new" )
end
)" ) );
    CHECK( scripts.mRuntime.Enabled( a ) );
    REQUIRE( scripts.Call( a, OnUpdate ) );
    CHECK( scripts.mRecorded == vector<string>{ "old", "old", "new" } );
    CHECK( lua_gettop( scripts.L() ) == 0 );
}

TEST_CASE( "What a subscriber does to the list of an event is felt from the next event" )
{
    Scripts scripts;
    const auto listener = scripts.Load( "listener.luau", R"(
props { name = "" }
function on_start( self )
    on( "ping", function( self, n )
        record( self.name .. n )
        if self.name == "first" then
            on( "ping", function( self, n ) record( "late" .. n ) end )
        end
        if self.name == "eater" then
            destroy()
        end
    end )
end
)" );
    auto firstMaybe = scripts.TryMakeWith( listener, "{ name = 'first' }", "/first" );
    auto eaterMaybe = scripts.TryMakeWith( listener, "{ name = 'eater' }", "/eater" );
    auto victimMaybe = scripts.TryMakeWith( listener, "{ name = 'victim' }", "/victim" );
    auto lastMaybe = scripts.TryMakeWith( listener, "{ name = 'last' }", "/last" );
    REQUIRE( ( firstMaybe and eaterMaybe and victimMaybe and lastMaybe ) );
    for ( const ScriptInstanceHandle instanceHandle : { *firstMaybe, *eaterMaybe, *victimMaybe, *lastMaybe } )
        REQUIRE( scripts.Call( instanceHandle, OnStart ) );
    scripts.mDoomedHandle = *victimMaybe;

    // The pass goes over a copy of the list: the subscriber added in it joins
    // from the next event, and the instance taken out mid-pass is skipped, the
    // ones after it heard all the same.
    scripts.mRuntime.Emit( "ping", "1" );
    CHECK( scripts.mRecorded == vector<string>{ "first1", "eater1", "last1" } );
    CHECK_FALSE( scripts.mRuntime.Alive( *victimMaybe ) );

    scripts.mRecorded.clear();
    scripts.mRuntime.Emit( "ping", "2" );
    CHECK( scripts.mRecorded == vector<string>{ "first2", "eater2", "last2", "late2" } );
    CHECK( lua_gettop( scripts.L() ) == 0 );
}

TEST_CASE( "A wait of no time, or of less, is over at the next tick" )
{
    Scripts scripts;
    const auto sleeper = scripts.Load( "sleeper.luau", R"(
function on_start( self )
    start( function()
        self.step = 1
        wait( 0 )
        self.step = 2
        wait( -5 )
        self.step = 3
    end )
end
)" );
    const auto a = scripts.Make( sleeper );
    REQUIRE( scripts.Call( a, OnStart ) );
    CHECK( scripts.Number( a, "step" ) == 1 );
    scripts.mRuntime.Tick( 0 );
    CHECK( scripts.Number( a, "step" ) == 2 );
    scripts.mRuntime.Tick( 0 );
    CHECK( scripts.Number( a, "step" ) == 3 );
    CHECK( lua_gettop( scripts.L() ) == 0 );
}

TEST_CASE( "A wait of NaN or of for ever is an error" )
{
    Scripts scripts;
    LogWatch log;
    const auto sleeper = scripts.Load( "sleeper.luau", R"(
props { seconds = 0 }
function on_start( self )
    start( function()
        wait( 0 )
        wait( self.seconds )
    end )
end
)" );
    // Like any error in a coroutine, it switches the instance off.
    const auto nanMaybe = scripts.TryMakeWith( sleeper, "{ seconds = 0 / 0 }", "/nan" );
    const auto hugeMaybe = scripts.TryMakeWith( sleeper, "{ seconds = math.huge }", "/huge" );
    REQUIRE( ( nanMaybe and hugeMaybe ) );
    REQUIRE( scripts.Call( *nanMaybe, OnStart ) );
    REQUIRE( scripts.Call( *hugeMaybe, OnStart ) );
    scripts.mRuntime.Tick( 0 );
    CHECK_FALSE( scripts.mRuntime.Enabled( *nanMaybe ) );
    CHECK_FALSE( scripts.mRuntime.Enabled( *hugeMaybe ) );
    CHECK( log.Saw( LogLevel::Error, { "/nan", "wait takes a number of seconds, got nan" } ) );
    CHECK( log.Saw( LogLevel::Error, { "/huge", "wait takes a number of seconds, got inf" } ) );
    CHECK( lua_gettop( scripts.L() ) == 0 );
}

TEST_CASE( "Events reach subscribers in order and leave with them" )
{
    Scripts scripts;
    const auto listener = scripts.Load( "listener.luau", R"(
props { name = "" }
function on_start( self )
    on( "door_opened", function( self, door )
        if self.name == "grumpy" then error( "not interested" ) end
        record( self.name .. ":" .. door )
    end )
end
)" );
    const auto opener = scripts.Load( "opener.luau", R"(
function on_hit( self )
    emit( "door_opened", "north" )
end
)" );
    auto aMaybe = scripts.TryMakeWith( listener, "{ name = 'a' }", "/a" );
    auto grumpyMaybe = scripts.TryMakeWith( listener, "{ name = 'grumpy' }", "/grumpy" );
    auto bMaybe = scripts.TryMakeWith( listener, "{ name = 'b' }", "/b" );
    auto cMaybe = scripts.TryMakeWith( listener, "{ name = 'c' }", "/c" );
    REQUIRE( ( aMaybe and grumpyMaybe and bMaybe and cMaybe ) );
    for ( const ScriptInstanceHandle instanceHandle : { *aMaybe, *grumpyMaybe, *bMaybe, *cMaybe } )
        REQUIRE( scripts.Call( instanceHandle, OnStart ) );

    const auto door = scripts.Make( opener, "/door" );
    REQUIRE( scripts.Call( door, OnHit ) );
    CHECK( scripts.mRecorded == vector<string>{ "a:north", "b:north", "c:north" } );
    CHECK_FALSE( scripts.mRuntime.Enabled( *grumpyMaybe ) );

    // b leaves, and a newcomer takes its slot without inheriting its
    // subscription; C++ emits too.
    scripts.mRuntime.Destroy( *bMaybe );
    auto newcomerMaybe = scripts.TryMakeWith( listener, "{ name = 'new' }", "/new" );
    REQUIRE( newcomerMaybe );
    CHECK( newcomerMaybe->mIndex == bMaybe->mIndex );
    scripts.mRecorded.clear();
    scripts.mRuntime.Emit( "door_opened", "south" );
    CHECK( scripts.mRecorded == vector<string>{ "a:south", "c:south" } );
    CHECK( lua_gettop( scripts.L() ) == 0 );
}

TEST_CASE( "A --!native file runs the same as interpreted" )
{
    Scripts scripts;
    const auto math = scripts.Load( "math.luau", R"(--!native
function on_update( self, dt )
    local sum = vector.zero
    for i = 1, 1000 do
        sum += vector.create( i, i * 2, 1 ) * 0.5
    end
    self.total = sum.x + sum.y + sum.z
end
)" );
    const auto a = scripts.Make( math );
    REQUIRE( scripts.Call( a, OnUpdate ) );
    CHECK( scripts.Number( a, "total" ) == doctest::Approx( 0.5 * ( 500500 + 1001000 + 1000 ) ) );
#ifdef BUBBLE_LUAU_CODEGEN
    // Desktop CPUs are all ones Luau makes code for; the web has no codegen.
    CHECK( scripts.mState.NativeCode() );
#endif
}

TEST_CASE( "What synced and owned declare is in self, each instance its own, and told by name in one order" )
{
    Scripts scripts;
    const auto script = scripts.Load( "hero.luau", R"(
props { speed = 4 }
locals { l_shown = 0 }
synced { score = 0, health = 100, items = {} }
owned { pitch = 0.5 }
)" );
    const auto first = *scripts.mRuntime.TryCreate( script, "/first" );
    const auto second = *scripts.mRuntime.TryCreate( script, "/second" );
    scripts.mRuntime.Self( first )["items"]["sword"] = 1;
    CHECK( scripts.mRuntime.Self( second )["items"]["sword"].IsNil() );
    CHECK( scripts.mRuntime.Self( second )["health"].TryAs<f64>() == 100 );
    const ScriptRuntime::SharedNames names = scripts.mRuntime.SharedOf( first );
    CHECK( names.mSynced == vector<string>{ "health", "items", "score" } );
    CHECK( names.mOwned == vector<string>{ "pitch" } );
    CHECK( scripts.mRuntime.SharedOf( {} ).mSynced.empty() );
}

TEST_CASE( "A synced or owned value is data, and self has one of each name" )
{
    Scripts scripts;
    const auto says = [&]( string_view path, string_view source, string_view expected ) {
        CHECK_MESSAGE( scripts.LoadError( string( path ), string( source ) ).find( expected ) != string::npos,
                       scripts.LoadError( string( path ), string( source ) ) );
    };
    says( "a.luau", "synced { hit = function() end }", "value in synced hit: value: a function cannot be saved" );
    says( "b.luau", "props { health = 1 }\nsynced { health = 0 }", "health is both a prop and a value in synced" );
    says( "c.luau", "synced { pitch = 1 }\nowned { pitch = 0 }",
          "pitch is both a value in synced and a value in owned" );
    says( "d.luau", "owned { entity = 1 }", "a value in owned cannot be called 'entity'" );
    says( "e.luau", "synced { a = 1 }\nsynced { b = 1 }", "synced is declared once, at the top of the file" );
}
