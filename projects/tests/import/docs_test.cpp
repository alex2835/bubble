// docs/ against the engine: the components' reference is what the engine
// writes now, everything in it described; the guides' scripts, materials and
// graphs pass the checks a project's do, and the fields they name are there.
#include "bubble/audio/audio.hpp"
#include "bubble/core/utf8.hpp"
#include "bubble/data/value_json.hpp"
#include "bubble/import/animation_graph_importer.hpp"
#include "bubble/import/language_importer.hpp"
#include "bubble/import/material_importers.hpp"
#include "bubble/import/project_setup.hpp"
#include "bubble/import/script_importer.hpp"
#include "bubble/scripts/component_reference.hpp"
#include "bubble/scripts/script_api.hpp"
#include "bubble/scripts/script_declarations.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/filesystem.hpp"
#include "bubble/types/stream.hpp"
#include <cstdlib>
#include <doctest.h>

using namespace bubble;

namespace
{
// The engine as the editor and the runner have it: every module.
struct Engine
{
    AssetCatalog mCatalog;
    Scope<AudioDevice> mAudio = AudioDevice::Offline();
    App mApp{ AppOptions{ .mThreads = 1 } };
    AssetRegistry mAssets{ mCatalog, AssetRegistry::AtOnce( []( const AssetId&, string_view ) {
                               return expected<string, string>( unexpected( "no such file"s ) );
                           } ),
                           mApp.GetJobs() };

    Engine() { AddEngineModules( mApp, mAssets, *mAudio, ScriptModuleOptions{} ); }
};

OsPath DocsFolder()
{
    return PathFromUtf8( BUBBLE_TEST_SOURCE_DIR ) / ".." / ".." / "docs";
}

// With \n alone: git may have put \r\n into the working copy.
string ReadDoc( const OsPath& path )
{
    ifstream file( path, ios::binary );
    ostringstream bytes;
    bytes << file.rdbuf();
    string text = std::move( bytes ).str();
    erase( text, '\r' );
    return text;
}

struct Guide
{
    string mName;
    string mText;
};

vector<Guide> ReadGuides()
{
    vector<Guide> guides;
    for ( const auto& entry : fs::directory_iterator( DocsFolder() ) )
        if ( entry.path().extension() == ".md" and entry.path().filename() != "components.md" )
            guides.push_back(
                Guide{ .mName = PathToUtf8( entry.path().filename() ), .mText = ReadDoc( entry.path() ) } );
    ranges::sort( guides, {}, &Guide::mName );
    return guides;
}

// The code between ```<language> and ```, each block.
vector<string> CodeIn( const string& text, string_view language )
{
    const string open = format( "\n```{}\n", language );
    vector<string> blocks;
    for ( size_t at = text.find( open ); at != string::npos; at = text.find( open, at ) )
    {
        at += open.size();
        const size_t end = text.find( "\n```", at );
        if ( end == string::npos )
            break;
        blocks.push_back( text.substr( at, end + 1 - at ) );
        at = end;
    }
    return blocks;
}
}

TEST_CASE( "Every component and every field of one says what it is" )
{
    Engine engine;
    const Reflection& reflection = engine.mApp.GetReflection();
    for ( const ComponentTypes::Type& type : engine.mApp.GetComponentTypes().All() )
    {
        const string component = type.mName.ToString();
        CHECK_MESSAGE( Reflection::InfoOf( type.mType ).mNote != nullptr,
                       format( "{}: say what it is with TypeBuilder::Note", component ) );
        reflection.ForEachField( type.mType, [&]( Name name, const MetaField& field ) {
            CHECK_MESSAGE( Reflection::InfoOf( field ).mTooltip != nullptr,
                           format( "{}.{}: say what it is with FieldInfo::mTooltip", component, name.ToString() ) );
        } );
    }
}

TEST_CASE( "A component's defaults are written to a file and read back as they were" )
{
    Engine engine;
    const Reflection& reflection = engine.mApp.GetReflection();
    for ( const ComponentTypes::Type& type : engine.mApp.GetComponentTypes().All() )
    {
        const string component = type.mName.ToString();
        const auto defaultsMaybe = reflection.TryToValue( type.mType.construct() );
        REQUIRE_MESSAGE( defaultsMaybe, component );
        const auto writtenMaybe = TryValueToJson( *defaultsMaybe, type.mValueType, component, engine.mCatalog );
        REQUIRE_MESSAGE( writtenMaybe, writtenMaybe.error() );
        const auto readMaybe = TryValueFromJson( *writtenMaybe, type.mValueType, component, engine.mCatalog );
        REQUIRE_MESSAGE( readMaybe, readMaybe.error() );
        CHECK_MESSAGE( *readMaybe == *defaultsMaybe, component );
    }
}

TEST_CASE( "docs/components.md is what the engine writes of its components" )
{
    Engine engine;
    const string written = WriteComponentReference( engine.mApp );
    const OsPath path = DocsFolder() / "components.md";
    if ( std::getenv( "BUBBLE_UPDATE_REFERENCES" ) != nullptr )
    {
        ofstream( path, ios::binary ) << written;
        MESSAGE( "wrote docs/components.md" );
        return;
    }
    CHECK_MESSAGE( ReadDoc( path ) == written,
                   "docs/components.md is behind the engine: run the tests with BUBBLE_UPDATE_REFERENCES set" );
}

TEST_CASE( "The guides' scripts, materials and animation graphs pass a project's checks" )
{
    Engine engine;
    ScriptCheck check;
    check.mDeclarations = WriteScriptDeclarations(
        engine.mApp,
        ScriptLabels{ .mActions = { "move_x", "move_z", "jump", "action", "throttle", "steer", "brake", "look_x",
                                    "look_y", "menu", "dive", "move_right", "move_forward", "use", "attack" } } );
    check.mAssetOf = []( const AssetPath& ) { return *AssetId::TryParse( "9c1e0f3a5b7d4e2c8a6f1b3d5e7c9a0b" ); };
    const vector<pair<string_view, Importer>> kinds{ { "luau", ScriptImporter( std::move( check ) ) },
                                                     { "json mat", MaterialImporter() },
                                                     { "json anim", AnimationGraphImporter() },
                                                     { "json lang", LanguageImporter() } };
    size_t checked = 0;
    for ( const Guide& guide : ReadGuides() )
        for ( const auto& [language, importer] : kinds )
            for ( const string& code : CodeIn( guide.mText, language ) )
            {
                const auto importedMaybe = importer.mImport( code, Json(), *AssetPath::TryFrom( "ru.lang" ) );
                CHECK_MESSAGE( importedMaybe, format( "{}: {}\n{}", guide.mName,
                                                      importedMaybe ? string() : importedMaybe.error(), code ) );
                ++checked;
            }
    CHECK( checked > 10 );
}

TEST_CASE( "A field a guide names as `component.field` is there" )
{
    Engine engine;
    const ScriptApi api = CollectScriptApi( engine.mApp );
    const auto known = [&]( const ComponentTypes::Type& type, string_view member ) {
        if ( ranges::any_of( type.mValueType.mFields,
                             [&]( const ValueTypeField& field ) { return field.mName.ToString() == member; } ) )
            return true;
        // A global of the same name has members of its own: water.surface.
        if ( ranges::any_of( api.AllGlobals(), [&]( const ScriptApi::Globals& globals ) {
                 return globals.mDeclaration.find( format( "declare {}:", type.mName.ToString() ) ) != string::npos and
                        globals.mDeclaration.find( format( " {}:", member ) ) != string::npos;
             } ) )
            return true;
        return ranges::any_of( api.Extensions(), [&]( const ScriptApi::Extension& extension ) {
            return extension.mComponent == type.mName and
                   extension.mDeclaration.find( format( " {}", member ) ) != string::npos;
        } );
    };
    const auto word = []( string_view text ) {
        size_t end = 0;
        while ( end < text.size() and ( ( text[end] >= 'a' and text[end] <= 'z' ) or
                                        ( text[end] >= '0' and text[end] <= '9' ) or text[end] == '_' ) )
            ++end;
        return text.substr( 0, end );
    };
    size_t named = 0;
    for ( const Guide& guide : ReadGuides() )
        for ( size_t at = guide.mText.find( '`' ); at != string::npos; at = guide.mText.find( '`', at + 1 ) )
        {
            const string_view rest = string_view( guide.mText ).substr( at + 1 );
            const string_view component = word( rest );
            if ( component.empty() or not rest.substr( component.size() ).starts_with( '.' ) )
                continue;
            const auto nameMaybe = Name::TryFrom( component );
            const auto typeMaybe = nameMaybe ? engine.mApp.GetComponentTypes().TryFind( *nameMaybe )
                                             : OptRef<const ComponentTypes::Type>();
            const string_view member = word( rest.substr( component.size() + 1 ) );
            if ( not typeMaybe or member.empty() )
                continue;
            CHECK_MESSAGE( known( *typeMaybe, member ),
                           format( "{}: there is no {}.{}", guide.mName, component, member ) );
            ++named;
        }
    CHECK( named > 50 );
}
