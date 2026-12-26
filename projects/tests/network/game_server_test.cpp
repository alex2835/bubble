// A dedicated server with every module of the engine and no window, and a
// client in its level.
#include "bubble/audio/audio.hpp"
#include "bubble/game/engine_setup.hpp"
#include "bubble/game/game_server.hpp"
#include "network/network_machines.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

TEST_CASE( "A dedicated server plays its level with no player of its own, goes on to the next, and quits" )
{
    SimulatedNetwork network( { .mDelay = 0.02 } );
    SharedProject project;
    const AssetId script = project.Script( "scripts/match.luau", R"(
props { next = asset() }
synced { players = 0 }
function on_player_joined( self, player ) self.players += 1 end
function on_player_left( self, player ) self.players -= 1 end
function on_start( self )
    network.on( "next", function( self ) game.load_level( self.next ) end )
    network.on( "quit", function( self ) game.quit() end )
end
)" );
    const AssetId first = project.IdOf( "levels/first.scene" );
    const AssetId second = project.IdOf( "levels/second.scene" );
    const auto level = [&]( const AssetId& next ) {
        return format( R"({{ "version": 1, "root": {{ "children": [ {{ "name": "match", "components": {{
            "networked": {{}}, "script": {{ "asset": {{ "asset": "{}" }}, "props": {{ "next": {{ "$asset": {{ "asset": "{}" }} }}
            }} }} }} }} ] }} }})",
                       script.ToString(), next.ToString() );
    };
    project.mFiles["levels/first.scene"] = level( second );
    project.mFiles["levels/second.scene"] = level( first );

    const Scope<AudioDevice> audio = AudioDevice::Offline();
    App app( AppOptions{ .mThreads = 1 } );
    AssetRegistry assets( project.mCatalog, AssetRegistry::AtOnce( [&]( const AssetId& assetId, string_view kind ) {
                              const auto found = project.mFiles.find( ImportedPath( assetId, kind ).View() );
                              if ( found == project.mFiles.end() )
                                  return expected<string, string>( unexpected( "no such file"s ) );
                              return expected<string, string>( found->second );
                          } ),
                          app.GetJobs() );
    const auto session = CreateRef<NetworkSession>(
        NetworkSessionOptions{ .mGame = "test",
                               .mOpen = [&]( const UdpOptions& options ) -> expected<Scope<Datagrams>, string> {
                                   return network.Open( 1, options.mPort );
                               },
                               .mClock = [&] { return network.mNow; } } );
    AddEngineModules( app, assets, *audio, ScriptModuleOptions{}, CreateRef<PlayerSettings>(), {}, session );
    RegisterEngineLoaders( assets );
    LevelLoader levels(
        [&]( const AssetPath& path ) -> expected<string, string> { return project.mFiles.at( path.String() ); },
        app.GetComponentTypes(), project.mCatalog );
    auto serverMaybe = GameServer::TryStart(
        app, assets, std::move( levels ), session,
        GameServerOptions{ .mLevel = first, .mServer = { .mName = "far away", .mMostPlayers = 2 } } );
    REQUIRE_MESSAGE( serverMaybe, serverMaybe.error() );
    GameServer& server = **serverMaybe;

    Machine client( project, network, 2 );
    client.Play( project.IdOf( "levels/menu.scene" ), [&]( Scene& scene ) {
        const Entity match = CreateChild( scene, scene.Root(), *Text::TryFrom( "match" ) );
        scene.Add<Networked>( match, Networked{} );
        scene.Add<Script>( match, Script{ .mAsset = script } );
    } );
    client.mSession->Join( "0.0.0.1" );
    bool on = true;
    const auto turns = [&]( u32 count ) {
        for ( u32 i = 0; i < count and on; ++i )
        {
            network.mNow += 1.0 / 60.0;
            on = server.Frame( 1.0 / 60.0 );
            client.Turn();
        }
    };
    turns( 120 );
    CHECK( session->LocalPlayer() == 0 );
    CHECK( client.mWorld->Level() == first );
    CHECK( client.Self( *client.TryFind( "/match" ) )["players"].TryAs<f64>() == 1 );

    const auto say = [&]( string_view name ) {
        const AssetId once =
            project.Script( format( "scripts/{}.luau", name ),
                            format( "function on_start( self ) network.to_server( \"{}\" ) end", name ) );
        AddScripted( client.GetScene(), name, once );
    };
    say( "next" );
    turns( 120 );
    CHECK( server.GetWorld().Level() == second );
    CHECK( client.mWorld->Level() == second );
    CHECK( client.Self( *client.TryFind( "/match" ) )["players"].TryAs<f64>() == 1 );
    say( "quit" );
    turns( 120 );
    CHECK_FALSE( on );
}
