#include "bubble/import/game_build.hpp"
#include "bubble/assets/asset_registry.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/core/utf8.hpp"
#include "bubble/game/game_manifest.hpp"
#include "bubble/game/game_pak.hpp"
#include "bubble/game/level_loader.hpp"
#include "bubble/import/language_importer.hpp"
#include "bubble/import/script_importer.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/project.hpp"

namespace bubble
{
namespace
{
constexpr string_view cLevelExtension = ".scene";
constexpr string_view cPrefabExtension = ".prefab";
#ifdef _WIN32
constexpr string_view cExecutableExtension = ".exe";
constexpr string_view cGpuLibrary = "wgpu_native.dll";
constexpr string_view cRuntime = "redist";
#else
constexpr string_view cExecutableExtension = "";
constexpr string_view cGpuLibrary = "libwgpu_native.so";
#endif
// Made by the engine's build beside its programs: cmake/licenses.cmake.
constexpr string_view cLicenses = "licenses.txt";

string_view ExtensionOf( const AssetPath& path )
{
    const size_t dot = path.View().rfind( '.' );
    return dot == string_view::npos ? string_view() : path.View().substr( dot );
}

expected<void, string> TryCopy( const OsPath& from, const OsPath& to )
{
    error_code error;
    fs::copy_file( from, to, fs::copy_options::overwrite_existing, error );
    if ( error )
        return unexpected( format( "{} cannot be copied to {}: {}", PathToUtf8( from ), PathToUtf8( to ),
                                   fs::exists( from ) ? "is the game running?" : "it is not there" ) );
    return {};
}
}

expected<GamePakBuild, string> TryBuildGamePak( ProjectAssets& project,
                                                const ComponentTypes& componentTypes,
                                                const OsPath& file )
{
    BUBBLE_PROFILE_ZONE();
    if ( const auto refreshMaybe = project.TryRefresh(); not refreshMaybe )
        return unexpected( refreshMaybe.error() );
    const ProjectFiles& files = project.GetFiles();
    const AssetCatalog& catalog = project.GetCatalog();
    vector<string> errors;

    GameManifest manifest;
    manifest.mCatalog = catalog;
    if ( const auto luaurcMaybe = files.TryRead( *AssetPath::TryFrom( ".luaurc" ) ) )
    {
        if ( auto aliasesMaybe = TryReadLuaurc( *luaurcMaybe ) )
            manifest.mAliases = std::move( *aliasesMaybe );
        else
            errors.push_back( format( ".luaurc: {}", aliasesMaybe.error() ) );
    }
    const auto settingsMaybe = files.TryRead( *AssetPath::TryFrom( cProjectFile ) );
    if ( not settingsMaybe )
        return unexpected( format( "{}: {}", cProjectFile, settingsMaybe.error() ) );
    if ( const auto readMaybe = TryReadProjectSettings( *settingsMaybe ); not readMaybe )
        errors.push_back( format( "{}:{}", cProjectFile, readMaybe.error() ) );
    else if ( not readMaybe->TryStartLevel( catalog ) )
        errors.push_back( format( "{}: start_level: no such level in the project", cProjectFile ) );

    // Every source that does not import, whichever look found it out.
    for ( string& error : project.Errors() )
        errors.push_back( std::move( error ) );

    // Every level loaded once, prefabs and all, before a player is the first
    // to.
    GamePakBuild build;
    const LevelLoader levels( [&files]( const AssetPath& path ) { return files.TryRead( path ); }, componentTypes,
                              catalog );
    for ( const AssetPath& path : catalog.Paths() )
    {
        ++build.mAssets;
        if ( ExtensionOf( path ) != cLevelExtension )
            continue;
        ++build.mLevels;
        if ( const auto sceneMaybe = levels.TryLoad( *catalog.TryIdOf( path ) ); not sceneMaybe )
            errors.push_back( sceneMaybe.error() );
    }
    if ( not errors.empty() )
    {
        string text = "the game is not built:";
        for ( const string& error : errors )
            text += "\n  " + error;
        return unexpected( std::move( text ) );
    }

    auto writerMaybe = GamePakWriter::TryCreate( file );
    if ( not writerMaybe )
        return unexpected( std::move( writerMaybe.error() ) );
    const auto tryAdd = [&]( const AssetPath& path ) -> expected<void, string> {
        const auto bytesMaybe = files.TryRead( path );
        if ( not bytesMaybe )
            return unexpected( format( "{}: {}", path.View(), bytesMaybe.error() ) );
        return writerMaybe->TryAdd( path.View(), *bytesMaybe );
    };
    for ( const AssetPath& path : catalog.Paths() )
    {
        const string_view extension = ExtensionOf( path );
        // What the engine reads as it is written; the rest is as imported.
        vector<AssetPath> wanted;
        if ( extension == cLevelExtension or extension == cPrefabExtension )
            wanted.push_back( path );
        if ( const auto importerMaybe = project.GetImporters().TryFind( extension ) )
        {
            const AssetId assetId = *catalog.TryIdOf( path );
            wanted.push_back( ImportedPath( assetId, importerMaybe->mKind ) );
            for ( const string& kind : importerMaybe->mMoreKinds )
                wanted.push_back( ImportedPath( assetId, kind ) );
        }
        for ( const AssetPath& one : wanted )
            if ( auto addedMaybe = tryAdd( one ); not addedMaybe )
                return unexpected( std::move( addedMaybe.error() ) );
    }
    if ( auto addedMaybe = writerMaybe->TryAdd( cProjectFile, *settingsMaybe ); not addedMaybe )
        return unexpected( std::move( addedMaybe.error() ) );
    if ( auto addedMaybe = writerMaybe->TryAdd( cGameManifest, WriteGameManifest( manifest ) ); not addedMaybe )
        return unexpected( std::move( addedMaybe.error() ) );
    const auto sizeMaybe = writerMaybe->TryFinish();
    if ( not sizeMaybe )
        return unexpected( sizeMaybe.error() );
    build.mSize = *sizeMaybe;
    return build;
}

string GameBuild::Describe() const
{
    return format( "{} built: {} assets, {} levels, game.pak {:.1f} MB",
                   PathToUtf8( OsPath( mExecutable ).make_preferred() ), mPak.mAssets, mPak.mLevels,
                   static_cast<f64>( mPak.mSize ) / ( 1024.0 * 1024.0 ) );
}

string GameFileName( string_view name )
{
    string made;
    for ( const char character : name )
        if ( static_cast<unsigned char>( character ) >= ' ' and
             string_view( "<>:\"/\\|?*" ).find( character ) == string_view::npos )
            made += character;
    // Windows takes neither at a name's end.
    while ( not made.empty() and ( made.back() == ' ' or made.back() == '.' ) )
        made.pop_back();
    while ( not made.empty() and made.front() == ' ' )
        made.erase( made.begin() );
    return made.empty() ? "game" : made;
}

OsPath GameFolderOf( const OsPath& projectRoot )
{
    return projectRoot / ".bubble" / "game";
}

expected<GameBuild, string> TryBuildGame( ProjectAssets& project,
                                          const ComponentTypes& componentTypes,
                                          const OsPath& tools,
                                          const OsPath& folder )
{
    const auto textMaybe = project.GetFiles().TryRead( *AssetPath::TryFrom( cProjectFile ) );
    const auto settingsMaybe = TryReadProjectSettings( textMaybe.value_or( string() ) );
    if ( not settingsMaybe )
        return unexpected( format( "{}:{}", cProjectFile, settingsMaybe.error() ) );
    error_code error;
    fs::create_directories( folder, error );
    if ( error )
        return unexpected( format( "{}: the folder cannot be made", PathToUtf8( folder ) ) );
    auto pakMaybe = TryBuildGamePak( project, componentTypes, folder / PathFromUtf8( cGamePakFile ) );
    if ( not pakMaybe )
        return unexpected( std::move( pakMaybe.error() ) );
    GameBuild build{ .mFolder = folder,
                     .mExecutable =
                         folder / PathFromUtf8( GameFileName( settingsMaybe->mName ) + string( cExecutableExtension ) ),
                     .mPak = *pakMaybe,
                     .mWarnings = {} };
    // A game lacking a translation plays on, in its main language there.
    build.mWarnings.append_range(
        CompareLanguages( project.GetFiles(), project.GetCatalog(), settingsMaybe->mLanguage ) );
    vector<pair<OsPath, OsPath>> copies;
    copies.emplace_back( tools / PathFromUtf8( "bubble_game" + string( cExecutableExtension ) ), build.mExecutable );
    copies.emplace_back( tools / PathFromUtf8( cGpuLibrary ), folder / PathFromUtf8( cGpuLibrary ) );
    copies.emplace_back( tools / PathFromUtf8( cLicenses ), folder / PathFromUtf8( cLicenses ) );
#ifdef _WIN32
    // Microsoft's runtime, laid there by the engine's release build alone.
    for ( const auto& entry : fs::directory_iterator( tools / PathFromUtf8( cRuntime ), error ) )
        copies.emplace_back( entry.path(), folder / entry.path().filename() );
    if ( copies.size() == 3 )
        build.mWarnings.push_back( "the engine here is a debug build: the game is slow and plays only where Visual "
                                   "Studio is installed; build it with the release one to give it away" );
#endif
    for ( const auto& [from, to] : copies )
        if ( auto copiedMaybe = TryCopy( from, to ); not copiedMaybe )
            return unexpected( std::move( copiedMaybe.error() ) );
    return build;
}
}
