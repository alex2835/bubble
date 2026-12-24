// The project's files as operators change them: a new asset from its
// template, a file renamed or deleted with its .import, a setting of how it
// imports. None is a step of a document's history: undo takes back edits,
// not files.
#include "bubble/assets/terrain_asset.hpp"
#include "bubble/core/log.hpp"
#include "bubble/import/import_file.hpp"
#include "bubble/import/model_materials.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "operator_helpers.hpp"

namespace bubble
{
namespace
{
using Result = expected<void, string>;

// What a new file of each kind starts as: the least its importer takes. A
// level and a prefab get their id from the next scan.
struct Template
{
    string_view mExtension;
    string_view mText;
};

constexpr array<Template, 6> cTemplates{
    Template{ ".mat", R"({
  "version": 1,
  "params": {}
}
)" },
    Template{ ".prefab", R"({
  "version": 1,
  "next_id": 1,
  "root": { "id": 0, "components": { "transform": {} } }
}
)" },
    Template{ ".scene", R"({
  "version": 1,
  "root": {}
}
)" },
    Template{ ".anim", R"({
  "parameters": {},
  "entry": "idle",
  "states": { "idle": {} },
  "transitions": []
}
)" },
    Template{ ".lang", R"({
  "version": 1,
  "name": "",
  "texts": {}
}
)" },
    Template{ ".luau", R"(local P = props {}

type Self = typeof( P ) & { entity: entity }

function on_update( self: Self, dt: number )
end
)" },
};

expected<AssetPath, string> TryPath( const OperatorArgs& args, Name name )
{
    auto pathMaybe = AssetPath::TryFrom( args.TryGet<Text>( name )->View() );
    if ( not pathMaybe )
        return unexpected( format( "{}: {}", name.ToString(), pathMaybe.error() ) );
    return *pathMaybe;
}

bool Exists( const Workspace& workspace, const AssetPath& path )
{
    return workspace.GetFiles().TryRead( path ).has_value();
}

Result RunCreate( Workspace& workspace, const OperatorArgs& args )
{
    auto pathMaybe = TryPath( args, "path"_n );
    if ( not pathMaybe )
        return unexpected( std::move( pathMaybe.error() ) );
    const AssetPath& path = *pathMaybe;
    const auto found =
        ranges::find_if( cTemplates, [&]( const Template& made ) { return path.View().ends_with( made.mExtension ); } );
    const bool terrain = path.View().ends_with( cTerrainExtension );
    if ( found == cTemplates.end() and not terrain )
        return unexpected(
            format( "{}: an asset is made as .mat, .prefab, .scene, .anim, .terrain or .luau", path.View() ) );
    if ( Exists( workspace, path ) )
        return unexpected( format( "{} is there already", path.View() ) );
    const string text = terrain ? WriteTerrainAsset( MakeTerrain( 257, 1.0f ) ) : string( found->mText );
    if ( auto writtenMaybe = workspace.GetFiles().TryWrite( path, text ); not writtenMaybe )
        return unexpected( format( "{}: {}", path.View(), writtenMaybe.error() ) );
    return {};
}

Result RunRename( Workspace& workspace, const OperatorArgs& args )
{
    auto fromMaybe = TryPath( args, "path"_n );
    if ( not fromMaybe )
        return unexpected( std::move( fromMaybe.error() ) );
    auto toMaybe = TryPath( args, "to"_n );
    if ( not toMaybe )
        return unexpected( std::move( toMaybe.error() ) );
    const AssetPath& from = *fromMaybe;
    const AssetPath& to = *toMaybe;
    if ( from == to )
        return {};
    if ( Exists( workspace, to ) )
        return unexpected( format( "{} is there already", to.View() ) );
    const ProjectFiles& files = workspace.GetFiles();
    if ( auto movedMaybe = files.TryMove( from, to ); not movedMaybe )
        return unexpected( format( "{}: {}", from.View(), movedMaybe.error() ) );
    // Its id goes along in its .import; an engine file keeps its own inside.
    const AssetPath importFile = ImportFileOf( from );
    if ( Exists( workspace, importFile ) )
        if ( auto movedMaybe = files.TryMove( importFile, ImportFileOf( to ) ); not movedMaybe )
            return unexpected( format( "{}: {}", importFile.View(), movedMaybe.error() ) );
    workspace.Moved( from, to );
    return {};
}

Result RunDelete( Workspace& workspace, const OperatorArgs& args )
{
    auto pathMaybe = TryPath( args, "path"_n );
    if ( not pathMaybe )
        return unexpected( std::move( pathMaybe.error() ) );
    const AssetPath& path = *pathMaybe;
    if ( workspace.TryFind( path ) )
        return unexpected( format( "{} is open: close it first", path.View() ) );
    const ProjectFiles& files = workspace.GetFiles();
    if ( auto removedMaybe = files.TryRemove( path ); not removedMaybe )
        return unexpected( format( "{}: {}", path.View(), removedMaybe.error() ) );
    if ( const AssetPath importFile = ImportFileOf( path ); Exists( workspace, importFile ) )
        if ( auto removedMaybe = files.TryRemove( importFile ); not removedMaybe )
            return unexpected( format( "{}: {}", importFile.View(), removedMaybe.error() ) );
    workspace.Removed( path );
    return {};
}

Result RunSetImport( Workspace& workspace, const OperatorArgs& args )
{
    auto pathMaybe = TryPath( args, "path"_n );
    if ( not pathMaybe )
        return unexpected( std::move( pathMaybe.error() ) );
    const AssetPath importPath = ImportFileOf( *pathMaybe );
    const ProjectFiles& files = workspace.GetFiles();
    const auto textMaybe = files.TryRead( importPath );
    if ( not textMaybe )
        return unexpected( format( "{} has no .import yet: the project's next look writes one", pathMaybe->View() ) );
    auto fileMaybe = TryParseImportFile( *textMaybe );
    if ( not fileMaybe )
        return unexpected( format( "{}: {}", importPath.View(), fileMaybe.error() ) );
    ImportFile& file = *fileMaybe;
    if ( not file.mSettings.TryAs<Json::Object>() )
        file.mSettings = Json( Json::Object() );
    Json::Object& settings = *file.mSettings.TryAs<Json::Object>();
    const string setting( args.TryGet<Text>( "setting"_n )->View() );
    const auto found = ranges::find( settings, setting, &Json::Member::mKey );
    // Left out, the value is the importer's own again.
    if ( const auto valueMaybe = args.TryFind( "value"_n ) )
    {
        Json value = PlainJson( *valueMaybe, workspace.GetAssets() );
        if ( found != settings.end() )
            found->mValue = std::move( value );
        else
            settings.push_back( Json::Member{ .mKey = setting, .mValue = std::move( value ) } );
    }
    else if ( found != settings.end() )
        settings.erase( found );
    else
        return {};
    if ( auto writtenMaybe = files.TryWrite( importPath, WriteImportFile( file ) ); not writtenMaybe )
        return unexpected( format( "{}: {}", importPath.View(), writtenMaybe.error() ) );
    return {};
}

Result RunExtractMaterials( Workspace& workspace, const OperatorArgs& args )
{
    auto pathMaybe = TryPath( args, "path"_n );
    if ( not pathMaybe )
        return unexpected( std::move( pathMaybe.error() ) );
    const auto madeMaybe = TryExtractMaterials( workspace.GetFiles(), *pathMaybe );
    if ( not madeMaybe )
        return unexpected( madeMaybe.error() );
    for ( const string& note : madeMaybe->mNotes )
        LogWarning( "{}", note );
    LogInfo( "{}: {} materials, {} files made", pathMaybe->View(), madeMaybe->mCount, madeMaybe->mWritten.size() );
    return {};
}
}

void AddAssetOperators( Operators& operators )
{
    operators.Add( Operator{ .mId = "asset.create",
                             .mLabel = "New Asset",
                             .mArgs = { Arg( "path", ValueKind::Text, cRequired ) },
                             .mEdits = false,
                             .mTryPoll = {},
                             .mTryRun = RunCreate } );
    operators.Add(
        Operator{ .mId = "asset.rename",
                  .mLabel = "Rename Asset",
                  .mArgs = { Arg( "path", ValueKind::Text, cRequired ), Arg( "to", ValueKind::Text, cRequired ) },
                  .mEdits = false,
                  .mTryPoll = {},
                  .mTryRun = RunRename } );
    operators.Add( Operator{ .mId = "asset.delete",
                             .mLabel = "Delete Asset",
                             .mArgs = { Arg( "path", ValueKind::Text, cRequired ) },
                             .mEdits = false,
                             .mTryPoll = {},
                             .mTryRun = RunDelete } );
    operators.Add( Operator{ .mId = "asset.set_import",
                             .mLabel = "Set Import Setting",
                             .mArgs = { Arg( "path", ValueKind::Text, cRequired ),
                                        Arg( "setting", ValueKind::Text, cRequired ), Arg( "value", ValueKind::Any ) },
                             .mEdits = false,
                             .mTryPoll = {},
                             .mTryRun = RunSetImport } );
    operators.Add( Operator{ .mId = "asset.extract_materials",
                             .mLabel = "Extract Materials",
                             .mArgs = { Arg( "path", ValueKind::Text, cRequired ) },
                             .mEdits = false,
                             .mTryPoll = {},
                             .mTryRun = RunExtractMaterials } );
}
}
