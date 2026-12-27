// A project built into a game: its pak written, read back and played by the
// engine alone, and what is wrong with a project refusing the build.
#include "bubble/audio/audio.hpp"
#include "bubble/core/utf8.hpp"
#include "bubble/game/game_manifest.hpp"
#include "bubble/game/game_pak.hpp"
#include "bubble/game/game_player.hpp"
#include "bubble/import/game_build.hpp"
#include "bubble/import/project_setup.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/stream.hpp"
#include "bubble/types/thread.hpp"
#include "bubble/world/project.hpp"
#include "bubble/world/world.hpp"
#include "log_watch.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
constexpr string_view cScript = R"(local lib = require( "@lib/speed" )
local P = props { bullet = asset( "prefabs/bullet.prefab" ) }
type Self = typeof( P ) & { entity: entity }

function on_start( self: Self )
    self.entity.transform.position = vector.create( lib.speed, 0, 0 )
    spawn( self.bullet )
end
)";

// A folder of its own under the system's temporary one, gone with it: no
// other run of the tests - a debug and a release one at once - has the same.
struct Folder
{
    OsPath mPath;

    explicit Folder( string_view name )
        : mPath( fs::temp_directory_path() /
                 PathFromUtf8( format( "bubble_{}_{}", name, AssetId::Generate().ToString() ) ) )
    {
        fs::remove_all( mPath );
        fs::create_directories( mPath );
    }
    ~Folder()
    {
        error_code error;
        fs::remove_all( mPath, error );
    }
};

// A project in memory with everything the engine has.
struct Project
{
    hmap<string, string> mFiles{
        { "project.bubble",
          R"({ "version": 1, "name": "Кто там?", "start_level": { "path": "levels/main.scene" }, "actions": {} })" },
        { ".luaurc", R"({ "aliases": { "lib": "scripts/lib" } })" },
        { "scripts/lib/speed.luau", "return { speed = 7 }" },
        { "scripts/walk.luau", string( cScript ) },
        { "scripts/walk.luau.import",
          R"({ "version": 1, "asset": "00000000000000000000000000000007", "settings": {} })" },
        { "prefabs/bullet.prefab",
          R"({ "version": 1, "next_id": 1, "root": { "id": 0, "components": { "transform": {} } } })" },
        { "levels/main.scene", R"({ "version": 1, "root": { "children": [
            { "name": "walker", "components": { "transform": {},
              "script": { "asset": { "asset": "00000000000000000000000000000007", "path": "scripts/walk.luau" } } } } ] } })" },
    };
    Scope<AudioDevice> mAudio = AudioDevice::Offline();
    App mApp;
    ProjectAssets mProject{ ProjectFiles::InMemory( mFiles ), Importers(), cEngineFileExtensions };
    AssetRegistry mAssets{ mProject.GetCatalog(),
                           AssetRegistry::AtOnce( [this]( const AssetId& assetId, string_view kind ) {
                               return mProject.GetFiles().TryRead( ImportedPath( assetId, kind ) );
                           } ),
                           mApp.GetJobs() };

    Project()
    {
        AddEngineModules( mApp, mAssets, *mAudio, ScriptModuleOptions{} );
        auto checkMaybe =
            TryProjectScriptCheck( mApp, mProject.GetFiles(), mProject.GetCatalog(), ScriptLabels{ .mActions = {} } );
        REQUIRE( checkMaybe );
        AddEngineImporters( mProject, mApp, std::move( *checkMaybe ) );
    }

    expected<GamePakBuild, string> TryBuild( const OsPath& file )
    {
        return TryBuildGamePak( mProject, mApp.GetComponentTypes(), file );
    }
};

void Write( const OsPath& file, string_view text )
{
    ofstream( file, ios::binary ) << text;
}

string Read( const OsPath& file )
{
    ostringstream text;
    text << ifstream( file, ios::binary ).rdbuf();
    return text.str();
}
}

TEST_CASE( "a pak gives back what was put in it, and says what it does not have" )
{
    const Folder folder( "pak" );
    const OsPath file = folder.mPath / "game.pak";
    auto writerMaybe = GamePakWriter::TryCreate( file );
    REQUIRE( writerMaybe );
    REQUIRE( writerMaybe->TryAdd( "one", "1" ) );
    REQUIRE( writerMaybe->TryAdd( "empty", "" ) );
    REQUIRE( writerMaybe->TryAdd( "levels/ночь.scene", string( 100'000, 'x' ) ) );
    CHECK_THROWS_AS( (void)writerMaybe->TryAdd( "one", "again" ), logic_error );
    CHECK_FALSE( fs::exists( file ) );
    const auto sizeMaybe = writerMaybe->TryFinish();
    REQUIRE( sizeMaybe );
    CHECK( *sizeMaybe == fs::file_size( file ) );

    const auto pakMaybe = GamePak::TryOpen( file );
    REQUIRE( pakMaybe );
    CHECK( pakMaybe->Count() == 3 );
    CHECK( pakMaybe->Has( "one" ) );
    CHECK( *pakMaybe->TryRead( "one" ) == "1" );
    CHECK( pakMaybe->TryRead( "empty" )->empty() );
    CHECK( *pakMaybe->TryRead( "levels/ночь.scene" ) == string( 100'000, 'x' ) );
    CHECK( pakMaybe->TryRead( "two" ).error() == "no two in game.pak" );
}

TEST_CASE( "a pak cut short, of another version or of something else does not open" )
{
    const Folder folder( "pak_broken" );
    const OsPath file = folder.mPath / "game.pak";
    CHECK( GamePak::TryOpen( file ).error().ends_with( "game.pak: cannot be read" ) );
    auto writerMaybe = GamePakWriter::TryCreate( file );
    REQUIRE( writerMaybe );
    REQUIRE( writerMaybe->TryAdd( "one", "some bytes" ) );
    REQUIRE( writerMaybe->TryFinish() );
    const string whole = Read( file );
    // However much of its end is missing.
    for ( size_t size = 0; size < whole.size(); ++size )
    {
        Write( file, string_view( whole ).substr( 0, size ) );
        CAPTURE( size );
        CHECK_FALSE( GamePak::TryOpen( file ) );
    }
    string other = whole;
    other[4] = 9;
    Write( file, other );
    CHECK( GamePak::TryOpen( file ).error().ends_with( "of version 9, this game reads 1: build it again" ) );
    Write( file, string( 200, 'x' ) );
    CHECK( GamePak::TryOpen( file ).error().ends_with( "cut short or not a game's data" ) );
}

TEST_CASE( "a built game plays from its pak alone, its scripts, libraries and prefabs in it" )
{
    const Folder folder( "build" );
    const OsPath file = folder.mPath / "game.pak";
    {
        Project project;
        const auto buildMaybe = project.TryBuild( file );
        REQUIRE_MESSAGE( buildMaybe, buildMaybe.error() );
        CHECK( buildMaybe->mLevels == 1 );
        CHECK( buildMaybe->mAssets == 4 );
        CHECK( buildMaybe->mSize == fs::file_size( file ) );
    }
    const auto pakMaybe = GamePak::TryOpen( file );
    REQUIRE( pakMaybe );
    const GamePak& pak = *pakMaybe;
    // No source goes to the player.
    CHECK_FALSE( pak.Has( "scripts/walk.luau" ) );
    const auto manifestMaybe = TryReadGameManifest( *pak.TryRead( cGameManifest ) );
    REQUIRE( manifestMaybe );
    CHECK( manifestMaybe->mAliases.at( "lib" ) == "scripts/lib" );

    const test::LogWatch log;
    const Scope<AudioDevice> audio = AudioDevice::Offline();
    App app;
    AssetRegistry assets( manifestMaybe->mCatalog,
                          AssetRegistry::AtOnce( [pak]( const AssetId& assetId, string_view kind ) {
                              return pak.TryRead( ImportedPath( assetId, kind ).View() );
                          } ),
                          app.GetJobs() );
    ScriptModuleOptions scripts;
    scripts.mAliases = manifestMaybe->mAliases;
    AddEngineModules( app, assets, *audio, std::move( scripts ) );
    RegisterEngineLoaders( assets );
    const LevelLoader levels( [pak]( const AssetPath& path ) { return pak.TryRead( path.View() ); },
                              app.GetComponentTypes(), manifestMaybe->mCatalog );
    const auto settingsMaybe = TryReadProjectSettings( *pak.TryRead( cProjectFile ) );
    REQUIRE( settingsMaybe );
    const AssetId level = *settingsMaybe->TryStartLevel( manifestMaybe->mCatalog );
    auto sceneMaybe = levels.TryLoad( level );
    REQUIRE_MESSAGE( sceneMaybe, sceneMaybe.error() );
    World world( app, std::move( *sceneMaybe ), WorldOptions{ .mLevel = level } );
    // Until its scripts and their prefab have loaded, on the pool.
    const auto bullet = [&] {
        return TryResolve( world.GetScene(), EntityPath{ *Text::TryFrom( "/bullet" ) } ).has_value();
    };
    for ( int i = 0; i < 500 and not bullet(); ++i )
    {
        world.Frame( 1.0 / 60.0 );
        app.GetJobs().RunMainQueue();
        this_thread::sleep_for( chrono::milliseconds( 1 ) );
    }
    CHECK( bullet() );
    CHECK( log.Entries().empty() );
}

TEST_CASE( "a project with something wrong is not built, everything wrong said at once" )
{
    const Folder folder( "build_wrong" );
    const OsPath file = folder.mPath / "game.pak";
    Project project;
    project.mFiles["scripts/broken.luau"] = "local x: number = \"text\"\nreturn x";
    project.mFiles["levels/bad.scene"] = R"({ "version": 1, "root": { "children": [
        { "name": "a", "components": { "no_such": {} } } ] } })";
    const auto buildMaybe = project.TryBuild( file );
    REQUIRE_FALSE( buildMaybe );
    const string& error = buildMaybe.error();
    CAPTURE( error );
    CHECK( error.starts_with( "the game is not built:\n  " ) );
    CHECK( error.find( "scripts/broken.luau:1" ) != string::npos );
    CHECK( error.find( "levels/bad.scene:" ) != string::npos );
    CHECK( error.find( "no_such" ) != string::npos );
    // Nothing half made is left.
    CHECK( fs::is_empty( folder.mPath ) );

    // Said again the next time, though no file changed since.
    CHECK_FALSE( project.TryBuild( file ) );
    project.mFiles.erase( "scripts/broken.luau" );
    project.mFiles.erase( "levels/bad.scene" );
    CHECK( project.TryBuild( file ) );
}

TEST_CASE( "a game without a start level is not built" )
{
    const Folder folder( "build_no_level" );
    Project project;
    project.mFiles["project.bubble"] = R"({ "version": 1, "name": "x", "actions": {} })";
    CHECK( project.TryBuild( folder.mPath / "game.pak" ).error() ==
           "the game is not built:\n  project.bubble: start_level: no such level in the project" );
}

TEST_CASE( "a game's folder has its executable under its own name, its data and the licenses" )
{
    const Folder folder( "build_folder" );
    const OsPath tools = folder.mPath / "tools";
    const OsPath game = folder.mPath / "out" / "game";
    fs::create_directories( tools );
    Project project;
    const auto build = [&] { return TryBuildGame( project.mProject, project.mApp.GetComponentTypes(), tools, game ); };
    CHECK( build().error().ends_with( "it is not there" ) );
#ifdef _WIN32
    const string program = "bubble_game.exe", made = "Кто там.exe", library = "wgpu_native.dll";
#else
    const string program = "bubble_game", made = "Кто там", library = "libwgpu_native.so";
#endif
    Write( tools / PathFromUtf8( program ), "the player" );
    Write( tools / PathFromUtf8( library ), "the gpu" );
    Write( tools / "licenses.txt", "the licenses" );
    const auto buildMaybe = build();
    REQUIRE_MESSAGE( buildMaybe, buildMaybe.error() );
    CHECK( buildMaybe->mExecutable == game / PathFromUtf8( made ) );
    CHECK( Read( buildMaybe->mExecutable ) == "the player" );
    CHECK( Read( game / PathFromUtf8( library ) ) == "the gpu" );
    CHECK( Read( game / "licenses.txt" ) == "the licenses" );
    CHECK( fs::exists( game / "game.pak" ) );
#ifdef _WIN32
    // A debug engine has no runtime a player may be given.
    REQUIRE( buildMaybe->mWarnings.size() == 1 );
    CHECK( buildMaybe->mWarnings[0].starts_with( "the engine here is a debug build" ) );
    fs::create_directories( tools / "redist" );
    Write( tools / "redist" / "vcruntime140.dll", "the runtime" );
#endif
    // What a language lacks is told, and the game built.
    project.mFiles["texts/en.lang"] = R"({ "version": 1, "texts": { "menu.play": "Play" } })";
    project.mFiles["texts/ru.lang"] = R"({ "version": 1, "texts": {} })";
    const auto lackingMaybe = build();
    REQUIRE_MESSAGE( lackingMaybe, lackingMaybe.error() );
    CHECK( lackingMaybe->mWarnings == vector<string>{ "ru.lang lacks menu.play" } );
    project.mFiles.erase( "texts/ru.lang" );
    // Built over the one before.
    const auto againMaybe = build();
    REQUIRE( againMaybe );
    CHECK( againMaybe->mWarnings.empty() );
#ifdef _WIN32
    CHECK( Read( game / "vcruntime140.dll" ) == "the runtime" );
#endif
}

TEST_CASE( "a game for the web is a page with its name in it, what it loads, its data and the licenses" )
{
    const Folder folder( "build_web" );
    // As the engine's own builds lie: each preset's programs in its bin.
    const OsPath tools = folder.mPath / "build" / "windows-release" / "bin";
    const OsPath player = folder.mPath / "build" / "web" / "bin";
    const OsPath game = folder.mPath / "out";
    fs::create_directories( tools );
    Project project;
    project.mFiles["project.bubble"] =
        R"({ "version": 1, "name": "A </script> \"b\"", "start_level": { "path": "levels/main.scene" }, "actions": {} })";
    const auto build = [&] {
        return TryBuildGame( project.mProject, project.mApp.GetComponentTypes(), tools, game, GameTarget::Web );
    };
    const auto missingMaybe = build();
    REQUIRE_FALSE( missingMaybe );
    CHECK( missingMaybe.error().starts_with(
        "the web's player is not built: build bubble_game with the preset \"web\"" ) );

    fs::create_directories( player );
    Write( player / "bubble_game.html", "<title>{{title}}</title><h1>{{title}}</h1><script>x={{title_json}}</script>" );
    Write( player / "bubble_game.js", "the script" );
    Write( player / "bubble_game.wasm", "the engine" );
    Write( player / "licenses.txt", "the licenses" );
    const auto buildMaybe = build();
    REQUIRE_MESSAGE( buildMaybe, buildMaybe.error() );
    CHECK( buildMaybe->mExecutable == game / "index.html" );
    CHECK( buildMaybe->mWarnings.empty() );
    const string name = "A &lt;/script&gt; &quot;b&quot;";
    CHECK( Read( game / "index.html" ) ==
           "<title>" + name + "</title><h1>" + name + "</h1><script>x=\"A \\u003c/script> \\\"b\\\"\"</script>" );
    CHECK( Read( game / "bubble_game.js" ) == "the script" );
    CHECK( Read( game / "bubble_game.wasm" ) == "the engine" );
    CHECK( Read( game / "licenses.txt" ) == "the licenses" );
    CHECK( GamePak::TryOpen( game / "game.pak" ) );

    // Beside the engine's programs it is taken first.
    fs::create_directories( tools / "web" );
    for ( const string_view file : { "bubble_game.html", "bubble_game.js", "bubble_game.wasm", "licenses.txt" } )
        Write( tools / "web" / PathFromUtf8( file ), "nearer" );
    REQUIRE( build() );
    CHECK( Read( game / "bubble_game.js" ) == "nearer" );
}

TEST_CASE( "a game's name becomes one a file may have" )
{
    CHECK( GameFileName( "Bubble: the game?" ) == "Bubble the game" );
    CHECK( GameFileName( "  a/b\\c... " ) == "abc" );
    CHECK( GameFileName( "???" ) == "game" );
    CHECK( GameFileName( "" ) == "game" );
}

TEST_CASE( "--frames and --screenshot are read as every program that plays takes them" )
{
    const char* const arguments[] = { "game", "--frames", "12", "--screenshot", "a.png", "--other", "--frames", "1x" };
    PlayOptions options;
    int at = 1;
    CHECK( *TryTakePlayOption( options, 8, arguments, at ) );
    CHECK( at == 2 );
    CHECK( options.mFramesMaybe == opt<u64>( 12 ) );
    at = 3;
    CHECK( *TryTakePlayOption( options, 8, arguments, at ) );
    CHECK( options.mScreenshot == "a.png" );
    at = 5;
    CHECK_FALSE( *TryTakePlayOption( options, 8, arguments, at ) );
    CHECK( at == 5 );
    at = 6;
    CHECK( TryTakePlayOption( options, 8, arguments, at ).error() == "--frames 1x: a whole number of frames" );
    CHECK_FALSE( options.mTimings );
    const char* const timed[] = { "game", "--timings" };
    at = 1;
    CHECK( *TryTakePlayOption( options, 2, timed, at ) );
    CHECK( at == 1 );
    CHECK( options.mTimings );
}
