// bubble_game [--frames N] [--screenshot file.png] [--timings]
//
// A built game: plays the game.pak beside it, whatever it is called. Made
// into a game's folder by the build (bubble/import/game_build.hpp). What
// goes wrong is shown to the player and written to log.txt where the saves
// are. --frames quits after N frames, --screenshot writes the last one as a
// PNG, --timings logs what the frames' time went to: how a build is checked,
// and nothing is shown then.
#include "bubble/audio/audio.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/utf8.hpp"
#include "bubble/game/engine_setup.hpp"
#include "bubble/game/game_manifest.hpp"
#include "bubble/game/game_pak.hpp"
#include "bubble/game/game_player.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/project.hpp"

using namespace bubble;

namespace
{
expected<void, string> TryPlay( const PlayOptions& play, string& title )
{
    const auto platformMaybe = Platform::TryStart();
    if ( not platformMaybe )
        return unexpected( platformMaybe.error() );
    Platform& platform = **platformMaybe;

    const auto pakMaybe = GamePak::TryOpen( Platform::ExecutableFolder() / PathFromUtf8( cGamePakFile ) );
    if ( not pakMaybe )
        return unexpected( pakMaybe.error() );
    const GamePak& pak = *pakMaybe;
    const auto settingsTextMaybe = pak.TryRead( cProjectFile );
    if ( not settingsTextMaybe )
        return unexpected( settingsTextMaybe.error() );
    const auto settingsMaybe = TryReadProjectSettings( *settingsTextMaybe );
    if ( not settingsMaybe )
        return unexpected( format( "{}:{}", cProjectFile, settingsMaybe.error() ) );
    if ( not settingsMaybe->mName.empty() )
        title = settingsMaybe->mName;

    // What went wrong at a player's is read where the saves are.
    const auto folderMaybe = platform.TrySaveFolder( title );
    if ( folderMaybe )
        LogToFile( *folderMaybe / "log.txt" );
    else
        LogWarning( "{}", folderMaybe.error() );

    const auto manifestTextMaybe = pak.TryRead( cGameManifest );
    if ( not manifestTextMaybe )
        return unexpected( manifestTextMaybe.error() );
    const auto manifestMaybe = TryReadGameManifest( *manifestTextMaybe );
    if ( not manifestMaybe )
        return unexpected( manifestMaybe.error() );
    const AssetCatalog& catalog = manifestMaybe->mCatalog;
    const auto levelMaybe = settingsMaybe->TryStartLevel( catalog );
    if ( not levelMaybe )
        return unexpected( format( "{}: start_level: no such level in the game", cProjectFile ) );

    auto deviceMaybe = AudioDevice::TryStart();
    if ( not deviceMaybe )
        LogWarning( "{}", deviceMaybe.error() );
    const Scope<AudioDevice> audio = deviceMaybe ? std::move( *deviceMaybe ) : AudioDevice::Offline();
    const auto settings = CreateRef<PlayerSettings>();
    App app;
    AssetRegistry assets( catalog, AssetRegistry::AtOnce( [pak]( const AssetId& assetId, string_view kind ) {
                              return pak.TryRead( ImportedPath( assetId, kind ).View() );
                          } ),
                          app.GetJobs() );
    const auto localization = CreateRef<Localization>( assets );
    localization->SetMain( settingsMaybe->mLanguage );
    localization->SetPreferred( platform.PreferredLanguages() );
    AddEngineModules( app, assets, *audio,
                      ScriptModuleOptions{ .mGlobals = {},
                                           .mAliases = manifestMaybe->mAliases,
                                           .mTimeLimit = 1.0,
                                           .mProgress = CreateRef<ScriptProgress>(),
                                           .mSaves = folderMaybe ? SaveSlotsInFolder( *folderMaybe, app.GetJobs() )
                                                                 : Ref<SaveSlots>(),
                                           .mGameVersion = title },
                      settings, localization );
    RegisterEngineLoaders( assets );

    LevelLoader levels( [pak]( const AssetPath& path ) { return pak.TryRead( path.View() ); }, app.GetComponentTypes(),
                        catalog );
    const auto playerMaybe = GamePlayer::TryStart(
        app, assets, platform, *audio, std::move( levels ),
        GamePlayerOptions{ .mTitle = title,
                           .mActions = settingsMaybe->mActions,
                           .mLevel = *levelMaybe,
                           .mSettings = settings,
                           .mSettingsFile = folderMaybe ? *folderMaybe / cPlayerSettingsFile : OsPath() } );
    if ( not playerMaybe )
        return unexpected( playerMaybe.error() );
    return ( *playerMaybe )->TryPlay( play );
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
    if ( not play.mFramesMaybe )
        Platform::ShowError( title, playedMaybe.error() );
    return 1;
}
