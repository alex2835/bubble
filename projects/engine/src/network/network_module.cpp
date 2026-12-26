#include "bubble/network/network_module.hpp"
#include "bubble/scripts/script_api.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/world.hpp"
#include "network_world.hpp"

// The component and what scripts see of the network.
namespace bubble
{
namespace
{
constexpr u32 cMostPlayers = 64;

string StatusName( NetworkStatus status )
{
    switch ( status )
    {
        case NetworkStatus::Offline: break;
        case NetworkStatus::Hosting: return "hosting";
        case NetworkStatus::Joining: return "joining";
        case NetworkStatus::Joined: return "joined";
    }
    return "offline";
}

// host's options, each by its name.
ServerOptions OptionsFrom( const LuaValue& value )
{
    ServerOptions options;
    if ( value.IsNil() )
        return options;
    if ( not value.Is( LuaKind::Table ) )
        throw LuaError( "network.host( options ): a table - { name = \"...\", port = 28700, players = 8 }" );
    const LuaTable table( value );
    const auto whole = [&]( const char* name, f64 fallback, f64 low, f64 high ) {
        const LuaValue given = table.RawGet( name );
        const f64 number = given.IsNil() ? fallback : given.TryAs<f64>().value_or( -1 );
        if ( number < low or number > high or number != floor( number ) )
            throw LuaError( format( "network.host: {}: a whole number from {} to {}", name, low, high ) );
        return static_cast<u32>( number );
    };
    options.mName = table.RawGet( "name" ).TryAs<string>().value_or( "" );
    options.mPort = static_cast<u16>( whole( "port", cDefaultPort, 1, 65535 ) );
    options.mMostPlayers = whole( "players", options.mMostPlayers, 1, cMostPlayers );
    return options;
}

void ScriptsOfNetwork( ScriptApi& api )
{
    api.ExtendComponent(
        "networked"_n,
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            type.Property(
                    "mine",
                    [&world]( ScriptComponent& self ) { return world.Get<NetworkWorld>().IsMine( self.mEntity ); } )
                .Property( "velocity", [&world]( ScriptComponent& self ) {
                    return world.Get<NetworkWorld>().VelocityOf( self.mEntity );
                } );
        },
        "    mine: boolean\n    velocity: vector\n" );
    api.AddGlobals(
        []( LuaState& lua, World& world ) {
            const auto of = [&world]() -> NetworkWorld& { return world.Get<NetworkWorld>(); };
            LuaTable network = lua.NewTable();
            network["host"] = [of]( const LuaValue& options ) {
                return of().Session().TryHost( OptionsFrom( options ) ).has_value();
            };
            network["join"] = [of]( const string& address ) { of().Session().Join( address ); };
            network["leave"] = [of]() { of().Session().Leave(); };
            network["status"] = [of]() { return StatusName( of().Session().Status() ); };
            network["error"] = [of]() { return of().Session().Error(); };
            network["is_server"] = [of]() { return of().IsServer(); };
            network["player"] = [of]() { return of().LocalPlayer(); };
            network["players"] = [of, &lua]() {
                LuaTable players = lua.NewTable();
                for ( const NetworkSession::Player& player : of().Session().Players() )
                    players.Append( player.mId );
                return players;
            };
            network["ping"] = [of]( opt<u32> playerMaybe ) {
                const u32 wanted = playerMaybe.value_or( of().LocalPlayer() );
                for ( const NetworkSession::Player& player : of().Session().Players() )
                    if ( player.mId == wanted )
                        return player.mPing;
                return 0u;
            };
            network["search"] = [of, &lua]() {
                LuaTable servers = lua.NewTable();
                for ( const ServerSearch::Found& found : of().Session().Search() )
                {
                    LuaTable server = lua.NewTable();
                    server["name"] = found.mInfo.mName;
                    server["address"] = found.mAddress.ToString();
                    server["players"] = found.mInfo.mPlayers;
                    server["most_players"] = found.mInfo.mMostPlayers;
                    servers.Append( server );
                }
                return servers;
            };
            network["on"] = [&world]( const string& name, const LuaFunction& fn ) {
                world.Get<ScriptRuntime>().Subscribe( NetworkWorld::EventOf( name ), fn );
            };
            network["to_server"] = [of]( const string& name, const LuaRest& args ) { of().ToServer( name, args ); };
            network["to_all"] = [of]( const string& name, const LuaRest& args ) { of().ToAll( name, args ); };
            network["to_player"] = [of]( u32 player, const string& name, const LuaRest& args ) {
                of().ToPlayer( player, name, args );
            };
            lua.Globals()["network"] = network;
        },
        "-- Playing together. Offline a game is a server with one player, 1. An event's arguments are data and "
        "entities;\n"
        "-- who hears it is told first which player sent it, 0 for the server.\n"
        "declare network: {\n"
        "    host: (options: { name: string?, port: number?, players: number? }?) -> boolean,\n"
        "    join: (address: string) -> (),\n"
        "    leave: () -> (),\n"
        "    status: () -> \"offline\" | \"hosting\" | \"joining\" | \"joined\",\n"
        "    error: () -> string,\n"
        "    is_server: () -> boolean,\n"
        "    player: () -> number,\n"
        "    players: () -> { number },\n"
        "    ping: (player: number?) -> number,\n"
        "    search: () -> { { name: string, address: string, players: number, most_players: number } },\n"
        "    on: <A...>(name: string, fn: (A...) -> ()) -> (),\n"
        "    to_server: (name: string, ...unknown) -> (),\n"
        "    to_all: (name: string, ...unknown) -> (),\n"
        "    to_player: (player: number, name: string, ...unknown) -> (),\n"
        "}\n" );
    api.AddCallback( "on_player_joined", "on_player_joined( self, player: number )" );
    api.AddCallback( "on_player_left", "on_player_left( self, player: number )" );
    api.AddCallback( "on_synced", "on_synced( self, name: string )" );
    api.BeforeStart( []( World& world, Entity entity, ScriptInstanceHandle instanceHandle ) {
        world.Get<NetworkWorld>().Starting( entity, instanceHandle );
    } );
}
}

ModuleType NetworkModule( Ref<NetworkSession> session )
{
    return ModuleType{
        .mName = "network",
        .mDescribe =
            []( Reflection& reflection, ComponentTypes& componentTypes ) {
                reflection.Type<Networked>( "networked" )
                    .Note( "The same entity on every machine that plays the level: moved by its owner's, shown by the "
                           "others" )
                    .Field<&Networked::mOwner>(
                        "owner", { .mMin = 0,
                                   .mTooltip = "The player whose machine moves it and writes its script's owned "
                                               "values; 0: the server's. The server sets it" } );
                componentTypes.Add<Networked>( "network" );
            },
        .mCreate = [session = std::move( session )]( World& world ) -> Scope<Module> {
            return CreateScope<NetworkWorld>( world, session );
        },
        .mScripts = &ScriptsOfNetwork,
    };
}
}
