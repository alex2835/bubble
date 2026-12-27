// bubble_game [--frames N] [--screenshot file.png] [--timings] [--level path]
//             [--host | --server | --join address] [--port N] [--players N] [--name text]
//
// A built game: plays the game.pak beside it, whatever it is called. Made
// into a game's folder by the build (bubble/import/game_build.hpp). What
// goes wrong is shown to the player and written to log.txt where the saves
// are. --frames quits after N frames, --screenshot writes the last one as a
// PNG, --timings logs what the frames' time went to: how a build is checked,
// and nothing is shown then. --server runs the game for others to join, with
// no window; the rest is bubble/game/play_options.hpp's.
//
// On the web it is the page's bubble_game.js: web/index.html fetches
// game.pak and puts it beside it before main.
#include "bubble/audio/audio.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/utf8.hpp"
#include "bubble/game/engine_setup.hpp"
#include "bubble/game/game_manifest.hpp"
#include "bubble/game/game_pak.hpp"
#include "bubble/game/game_player.hpp"
#include "bubble/game/game_server.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/project.hpp"

using namespace bubble;

namespace
{
// A game being played and all it stands on, each outliving what is below it.
// Not on main's stack: a page goes on after main has returned.
struct Played
{
    Scope<Platform> mPlatform;
    GamePak mPak;
    ProjectSettings mProject;
    GameManifest mManifest;
    Scope<AudioDevice> mAudio;
    App mApp;
    AssetRegistry mAssets{ mManifest.mCatalog,
                           AssetRegistry::AtOnce( [pak = mPak]( const AssetId& assetId, string_view kind ) {
                               return pak.TryRead( ImportedPath( assetId, kind ).View() );
                           } ),
                           mApp.GetJobs() };
    Ref<PlayerSettings> mSettings = CreateRef<PlayerSettings>();
    Ref<Localization> mLocalization = CreateRef<Localization>( mAssets );
    Ref<NetworkSession> mNetwork;
    Scope<GamePlayer> mPlayer;

    Played( Scope<Platform> platform,
            GamePak pak,
            ProjectSettings project,
            GameManifest manifest,
            Scope<AudioDevice> audio )
        : mPlatform( std::move( platform ) ),
          mPak( std::move( pak ) ),
          mProject( std::move( project ) ),
          mManifest( std::move( manifest ) ),
          mAudio( std::move( audio ) )
    {
    }
};

expected<void, string> TryPlay( const PlayOptions& play, string& title )
{
    const bool serves = play.mPlay == PlayOptions::Play::Serve;
    // A server's machine need not have a screen, nor speakers.
    auto platformMaybe =
        Platform::TryStart( PlatformOptions{ .mVideoDriver = serves ? "dummy" : "", .mMouseAsTouch = false } );
    if ( not platformMaybe )
        return unexpected( platformMaybe.error() );

    auto pakMaybe = GamePak::TryOpen( Platform::ExecutableFolder() / PathFromUtf8( cGamePakFile ) );
    if ( not pakMaybe )
        return unexpected( pakMaybe.error() );
    const auto settingsTextMaybe = pakMaybe->TryRead( cProjectFile );
    if ( not settingsTextMaybe )
        return unexpected( settingsTextMaybe.error() );
    auto settingsMaybe = TryReadProjectSettings( *settingsTextMaybe );
    if ( not settingsMaybe )
        return unexpected( format( "{}:{}", cProjectFile, settingsMaybe.error() ) );
    if ( not settingsMaybe->mName.empty() )
        title = settingsMaybe->mName;

    // What went wrong at a player's is read where the saves are; a
    // browser's own console has it.
    const auto folderMaybe = ( *platformMaybe )->TrySaveFolder( title );
    if ( not folderMaybe )
        LogWarning( "{}", folderMaybe.error() );
#ifndef __EMSCRIPTEN__
    else
        LogToFile( *folderMaybe / ( serves ? "server_log.txt" : "log.txt" ) );
#endif

    const auto manifestTextMaybe = pakMaybe->TryRead( cGameManifest );
    if ( not manifestTextMaybe )
        return unexpected( manifestTextMaybe.error() );
    auto manifestMaybe = TryReadGameManifest( *manifestTextMaybe );
    if ( not manifestMaybe )
        return unexpected( manifestMaybe.error() );
    const auto levelMaybe = TryLevelToPlay( play, *settingsMaybe, manifestMaybe->mCatalog );
    if ( not levelMaybe )
        return unexpected( levelMaybe.error() );

    Scope<AudioDevice> audio = AudioDevice::Offline();
    if ( not serves )
    {
        if ( auto deviceMaybe = AudioDevice::TryStart() )
            audio = std::move( *deviceMaybe );
        else
            LogWarning( "{}", deviceMaybe.error() );
    }
    auto played = CreateScope<Played>( std::move( *platformMaybe ), std::move( *pakMaybe ), std::move( *settingsMaybe ),
                                       std::move( *manifestMaybe ), std::move( audio ) );
    App& app = played->mApp;
    AssetRegistry& assets = played->mAssets;
    played->mLocalization->SetMain( played->mProject.mLanguage );
    played->mLocalization->SetPreferred( played->mPlatform->PreferredLanguages() );
    played->mNetwork = CreateRef<NetworkSession>( NetworkSessionOptions{ .mGame = title } );
    AddEngineModules( app, assets, *played->mAudio,
                      ScriptModuleOptions{ .mGlobals = {},
                                           .mAliases = played->mManifest.mAliases,
                                           .mTimeLimit = 1.0,
                                           .mProgress = CreateRef<ScriptProgress>(),
                                           .mSaves = folderMaybe ? SaveSlotsInFolder( *folderMaybe, app.GetJobs() )
                                                                 : Ref<SaveSlots>(),
                                           .mGameVersion = title },
                      played->mSettings, played->mLocalization, played->mNetwork );
    RegisterEngineLoaders( assets );

    LevelLoader levels( [pak = played->mPak]( const AssetPath& path ) { return pak.TryRead( path.View() ); },
                        app.GetComponentTypes(), played->mManifest.mCatalog );
    if ( serves )
    {
        ServerOptions server = play.mServer;
        if ( server.mName.empty() )
            server.mName = title;
        const auto serverMaybe = GameServer::TryStart( app, assets, std::move( levels ), played->mNetwork,
                                                       GameServerOptions{ .mLevel = *levelMaybe, .mServer = server } );
        if ( not serverMaybe )
            return unexpected( serverMaybe.error() );
        ( *serverMaybe )->Run( play.TrySeconds() );
        return {};
    }
    auto playerMaybe = GamePlayer::TryStart(
        app, assets, *played->mPlatform, *played->mAudio, std::move( levels ),
        GamePlayerOptions{ .mTitle = title,
                           .mActions = played->mProject.mActions,
                           .mLevel = *levelMaybe,
                           .mSettings = played->mSettings,
                           .mSettingsFile = folderMaybe ? *folderMaybe / cPlayerSettingsFile : OsPath(),
                           .mNetwork = played->mNetwork } );
    if ( not playerMaybe )
        return unexpected( playerMaybe.error() );
    played->mPlayer = std::move( *playerMaybe );
#ifdef __EMSCRIPTEN__
    // Till the page is closed.
    return played.release()->mPlayer->TryPlay( play );
#else
    return played->mPlayer->TryPlay( play );
#endif
}
}

int main( int argc, char** argv )
{
    PlayOptions play;
    for ( int at = 1; at < argc; ++at )
        if ( const auto takenMaybe = TryTakePlayOption( play, argc, argv, at ); not takenMaybe or not *takenMaybe )
        {
            LogError( "{}", takenMaybe ? format( "{}: not an argument", argv[at] ) : takenMaybe.error() );
            return 1;
        }
    string title = "bubble";
    const auto playedMaybe = TryPlay( play, title );
    if ( playedMaybe )
        return 0;
    LogError( "{}", playedMaybe.error() );
    if ( not play.mFramesMaybe and play.mPlay != PlayOptions::Play::Serve )
        Platform::ShowError( title, playedMaybe.error() );
    return 1;
}
