// bubble_runner <project.bubble> [--frames N] [--screenshot file.png] [--timings] [--level path]
//               [--host | --server | --join address] [--port N] [--players N] [--name text]
//               [--import-only] [--build [folder] | --build-web [folder]]
//
// Plays a project - its project.bubble, or the folder it is in -: its sources imported into .bubble/imported
// as it starts and again as they change - the registry reloading them -, its
// project.bubble's start level loaded and played with its actions. --frames
// quits after N frames, --screenshot writes the last one as a PNG, --timings
// logs at the end what the frames' time went to, not waiting for the display -
// with --frames, or until the window is closed -, and
// --import-only imports and quits: .import files are written for the sources
// that had none. --build makes the game that ships instead - its executable
// and its data, in .bubble/game when no folder is given -, --build-web the
// same as a page for a browser, in .bubble/game_web. --level starts with
// another level than the project's; --host lets others join from the start,
// --join joins one who does, --server runs the game for others alone, with no
// window, until Ctrl+C (bubble/game/play_options.hpp).
#include "bubble/audio/audio.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/utf8.hpp"
#include "bubble/game/game_player.hpp"
#include "bubble/game/game_server.hpp"
#include "bubble/import/game_build.hpp"
#include "bubble/import/project_assets.hpp"
#include "bubble/import/project_setup.hpp"
#include "bubble/import/script_importer.hpp"
#include "bubble/platform/platform.hpp"
#include "bubble/scene/engine_file.hpp"
#include "bubble/scripts/script_declarations.hpp"
#include "bubble/world/project.hpp"

using namespace bubble;

namespace
{
struct Arguments
{
    OsPath mRoot;
    PlayOptions mPlay;
    bool mImportOnly = false;
    // To build the game, and where; empty for the project's own place.
    opt<OsPath> mBuildMaybe;
    GameTarget mTarget = GameTarget::Desktop;
};

expected<Arguments, string> TryArguments( int argc, char** argv )
{
    Arguments arguments;
    bool rooted = false;
    for ( int at = 1; at < argc; ++at )
    {
        const string_view argument( argv[at] );
        const auto takenMaybe = TryTakePlayOption( arguments.mPlay, argc, argv, at );
        if ( not takenMaybe )
            return unexpected( takenMaybe.error() );
        if ( *takenMaybe )
            continue;
        if ( argument == "--import-only" )
            arguments.mImportOnly = true;
        else if ( argument == "--build" or argument == "--build-web" )
        {
            arguments.mTarget = argument == "--build" ? GameTarget::Desktop : GameTarget::Web;
            arguments.mBuildMaybe = OsPath();
            // Its folder, once the project itself is known.
            if ( rooted and at + 1 < argc and not string_view( argv[at + 1] ).starts_with( "--" ) )
                arguments.mBuildMaybe = PathFromUtf8( argv[++at] );
        }
        else if ( not rooted and not argument.starts_with( "--" ) )
        {
            // The project's file names its folder.
            arguments.mRoot = PathFromUtf8( argument );
            if ( arguments.mRoot.extension() == ".bubble" )
                arguments.mRoot = arguments.mRoot.has_parent_path() ? arguments.mRoot.parent_path() : OsPath( "." );
            rooted = true;
        }
        else
            return unexpected( format( "{}: not an argument", argument ) );
    }
    if ( not rooted )
        return unexpected(
            "bubble_runner <project.bubble> [--frames N] [--screenshot file.png] [--timings] [--level path] "
            "[--host | --server | --join address] [--port N] [--players N] [--name text] [--import-only] "
            "[--build [folder] | --build-web [folder]]"s );
    return arguments;
}

// What a refresh said, a line each.
void Report( const ProjectRefresh& refresh )
{
    for ( const string& warning : refresh.mWarnings )
        LogWarning( "{}", warning );
    for ( const string& error : refresh.mErrors )
        LogError( "{}", error );
    for ( const auto& [path, assetId] : refresh.mOrphans )
        LogWarning( "{}: an .import whose source is gone", path.View() );
}

}

int main( int argc, char** argv )
{
    const auto argumentsMaybe = TryArguments( argc, argv );
    if ( not argumentsMaybe )
    {
        LogError( "{}", argumentsMaybe.error() );
        return 1;
    }
    const Arguments& arguments = *argumentsMaybe;

    // The project's settings first: its actions are what scripts are
    // checked against.
    ProjectAssets project( ProjectFiles::FromDirectory( arguments.mRoot ), Importers(), cEngineFileExtensions );
    const auto settingsTextMaybe = project.GetFiles().TryRead( *AssetPath::TryFrom( cProjectFile ) );
    if ( not settingsTextMaybe )
    {
        LogError( "{}: {}", cProjectFile, settingsTextMaybe.error() );
        return 1;
    }
    const auto settingsMaybe = TryReadProjectSettings( *settingsTextMaybe );
    if ( not settingsMaybe )
    {
        LogError( "{}:{}", cProjectFile, settingsMaybe.error() );
        return 1;
    }
    const ProjectSettings& settings = *settingsMaybe;

    App app;
    AssetRegistry assets( project.GetCatalog(), AssetRegistry::FromDirectory( arguments.mRoot ), app.GetJobs() );
    const bool serves = arguments.mPlay.mPlay == PlayOptions::Play::Serve;
    // A server's machine need not have a screen, nor speakers.
    const auto platformMaybe =
        Platform::TryStart( PlatformOptions{ .mVideoDriver = serves ? "dummy" : "", .mMouseAsTouch = false } );
    if ( not platformMaybe )
    {
        LogError( "{}", platformMaybe.error() );
        return 1;
    }
    Platform& platform = **platformMaybe;
    Scope<AudioDevice> audio = AudioDevice::Offline();
    if ( not serves )
    {
        if ( auto deviceMaybe = AudioDevice::TryStart() )
            audio = std::move( *deviceMaybe );
        else
            LogWarning( "{}", deviceMaybe.error() );
    }
    Ref<SaveSlots> saves;
    OsPath settingsFile;
    const string game = settings.mName.empty() ? "bubble" : settings.mName;
    if ( auto folderMaybe = platform.TrySaveFolder( game ) )
    {
        saves = SaveSlotsInFolder( *folderMaybe, app.GetJobs() );
        settingsFile = *folderMaybe / cPlayerSettingsFile;
    }
    const auto playerSettings = CreateRef<PlayerSettings>();
    const auto localization = CreateRef<Localization>( assets );
    localization->SetMain( settings.mLanguage );
    localization->SetPreferred( platform.PreferredLanguages() );
    hmap<string, string> aliases;
    if ( const auto luaurcMaybe = project.GetFiles().TryRead( *AssetPath::TryFrom( ".luaurc" ) ) )
        if ( auto readMaybe = TryReadLuaurc( *luaurcMaybe ) )
            aliases = std::move( *readMaybe );
    const auto network = CreateRef<NetworkSession>( NetworkSessionOptions{ .mGame = game } );
    AddEngineModules( app, assets, *audio,
                      ScriptModuleOptions{ .mGlobals = {},
                                           .mAliases = aliases,
                                           .mTimeLimit = 1.0,
                                           .mProgress = CreateRef<ScriptProgress>(),
                                           .mSaves = saves,
                                           .mGameVersion = game },
                      playerSettings, localization, network );

    // Scripts are checked strictly against the engine's declarations with the
    // project's actions.
    auto scriptCheckMaybe = TryProjectScriptCheck( app, project.GetFiles(), project.GetCatalog(),
                                                   ScriptLabels{ .mActions = ActionNames( settings.mActions ) } );
    if ( not scriptCheckMaybe )
    {
        LogError( "{}", scriptCheckMaybe.error() );
        return 1;
    }
    // The same declarations under .bubble, out of the scan's sight, for an
    // editor's Luau language server to read; written when they change.
    const AssetPath declarationsPath = *AssetPath::TryFrom( ".bubble/bubble.d.luau" );
    if ( const string declarations = scriptCheckMaybe->mDeclarations;
         project.GetFiles().TryRead( declarationsPath ).value_or( string() ) != declarations )
        if ( auto writtenMaybe = project.GetFiles().TryWrite( declarationsPath, declarations ); not writtenMaybe )
            LogWarning( "{}: {}", declarationsPath.View(), writtenMaybe.error() );
    AddEngineImporters( project, app, std::move( *scriptCheckMaybe ) );
    const auto refreshMaybe = project.TryRefresh();
    if ( not refreshMaybe )
    {
        LogError( "{}", refreshMaybe.error() );
        return 1;
    }
    Report( *refreshMaybe );
    LogInfo( "{}: {} assets, {} imported", PathToUtf8( arguments.mRoot ), project.GetCatalog().Paths().size(),
             refreshMaybe->mImported.size() );
    if ( arguments.mImportOnly )
        return refreshMaybe->mErrors.empty() ? 0 : 1;

    if ( arguments.mBuildMaybe )
    {
        const auto buildMaybe =
            TryBuildGame( project, app.GetComponentTypes(), Platform::ExecutableFolder(),
                          arguments.mBuildMaybe->empty() ? GameFolderOf( arguments.mRoot, arguments.mTarget )
                                                         : *arguments.mBuildMaybe,
                          arguments.mTarget );
        if ( not buildMaybe )
        {
            LogError( "{}", buildMaybe.error() );
            return 1;
        }
        LogInfo( "{}", buildMaybe->Describe() );
        for ( const string& warning : buildMaybe->mWarnings )
            LogWarning( "{}", warning );
        return 0;
    }

    RegisterEngineLoaders( assets );
    const auto levelIdMaybe = TryLevelToPlay( arguments.mPlay, settings, project.GetCatalog() );
    if ( not levelIdMaybe )
    {
        LogError( "{}", levelIdMaybe.error() );
        return 1;
    }
    LevelLoader levels( [&project]( const AssetPath& path ) { return project.GetFiles().TryRead( path ); },
                        app.GetComponentTypes(), project.GetCatalog() );
    // The project's files looked at now and then: what changed imported and
    // reloaded, the game going on.
    f64 sinceLook = 0;
    const auto look = [&]( f64 elapsed ) {
        sinceLook += elapsed;
        if ( sinceLook <= 0.5 )
            return;
        sinceLook = 0;
        if ( const auto lookMaybe = project.TryRefresh() )
        {
            Report( *lookMaybe );
            for ( const AssetPath& path : lookMaybe->mImported )
                if ( auto reloadedMaybe = assets.TryReload( path ); not reloadedMaybe )
                    LogError( "{}", reloadedMaybe.error() );
        }
    };
    if ( serves )
    {
        ServerOptions server = arguments.mPlay.mServer;
        if ( server.mName.empty() )
            server.mName = game;
        const auto serverMaybe =
            GameServer::TryStart( app, assets, std::move( levels ), network,
                                  GameServerOptions{ .mLevel = *levelIdMaybe, .mServer = server } );
        if ( not serverMaybe )
        {
            LogError( "{}", serverMaybe.error() );
            return 1;
        }
        ( *serverMaybe )->Run( arguments.mPlay.TrySeconds(), look );
        return 0;
    }
    const auto playerMaybe = GamePlayer::TryStart( app, assets, platform, *audio, std::move( levels ),
                                                   GamePlayerOptions{ .mTitle = game,
                                                                      .mActions = settings.mActions,
                                                                      .mLevel = *levelIdMaybe,
                                                                      .mSettings = playerSettings,
                                                                      .mSettingsFile = settingsFile,
                                                                      .mNetwork = network } );
    if ( not playerMaybe )
    {
        LogError( "{}", playerMaybe.error() );
        return 1;
    }
    const auto playedMaybe = ( *playerMaybe )->TryPlay( arguments.mPlay, look );
    if ( not playedMaybe )
        LogError( "{}", playedMaybe.error() );
    return playedMaybe ? 0 : 1;
}
