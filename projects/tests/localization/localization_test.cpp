// A game's texts by language: the .lang files, the forms a count takes, which
// language is in use, and what a world makes of it - ui_text.key and scripts'
// localize.
#include "bubble/audio/audio.hpp"
#include "bubble/game/player_settings.hpp"
#include "bubble/import/language_importer.hpp"
#include "bubble/import/script_importer.hpp"
#include "bubble/localization/localization.hpp"
#include "bubble/scripts/script_declarations.hpp"
#include "log_watch.hpp"
#include "scripts/script_world.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr string_view cRussian = R"({
  "version": 1,
  "name": "Русский",
  "texts": {
    "menu.play": "Играть",
    "level": "Уровень {number}: {name}",
    "bananas": { "one": "{count} банан", "few": "{count} банана", "many": "{count} бананов" },
    "only_here": "Только тут"
  }
})";
constexpr string_view cEnglish = R"({
  "version": 1,
  "name": "English",
  "texts": {
    "menu.play": "Play",
    "level": "Level {number}: {name}",
    "bananas": { "one": "{count} banana", "other": "{count} bananas" }
  }
})";

string ErrorOf( string_view texts, string_view language = "ru" )
{
    const auto parsedMaybe = TryParseLanguage( format( R"({{ "version": 1, "texts": {} }})", texts ), language );
    return parsedMaybe ? "" : parsedMaybe.error();
}

vector<PluralForm> FormsOf( string_view language, const vector<f64>& counts )
{
    vector<PluralForm> forms;
    for ( const f64 count : counts )
        forms.push_back( PluralFormOf( language, count ) );
    return forms;
}

// A project with languages, and what its worlds have.
struct Languages
{
    ScriptWorld mScripts;
    Ref<PlayerSettings> mSettings = CreateRef<PlayerSettings>();
    Ref<Localization> mTexts = CreateRef<Localization>( mScripts.mAssets );

    Languages()
    {
        RegisterLanguageLoader( mScripts.mAssets );
        mScripts.mApp.AddModule( LocalizationModule( mTexts, mSettings ) );
        Write( "texts/ru.lang", cRussian );
        Write( "texts/en.lang", cEnglish );
        mTexts->SetMain( "ru" );
    }

    void Write( string_view path, string_view text )
    {
        const AssetPath assetPath = *AssetPath::TryFrom( path );
        if ( not mScripts.mCatalog.TryIdOf( assetPath ) )
            mScripts.mCatalog.Add( AssetId::Generate(), assetPath );
        mScripts.mFiles[ImportedPath( *mScripts.mCatalog.TryIdOf( assetPath ), cLanguageKind ).String()] =
            string( text );
    }
};

LocalizedValue Count( f64 count )
{
    return LocalizedValue{ .mName = "count", .mText = format( "{}", count ), .mNumberMaybe = count };
}
}

TEST_CASE( "A count takes the form its language gives it" )
{
    using enum PluralForm;
    CHECK( FormsOf( "ru", { 0, 1, 2, 4, 5, 11, 12, 14, 21, 22, 25, 101, 111, 1.5, -1 } ) ==
           vector<PluralForm>{ Many, One, Few, Few, Many, Many, Many, Many, One, Few, Many, One, Many, Other, One } );
    CHECK( FormsOf( "en", { 0, 1, 2, 21, 1.5 } ) == vector<PluralForm>{ Other, One, Other, Other, Other } );
    CHECK( FormsOf( "fr", { 0, 1, 1.5, 2 } ) == vector<PluralForm>{ One, One, One, Other } );
    CHECK( FormsOf( "pt_br", { 0, 1 } ) == vector<PluralForm>{ One, One } );
    CHECK( FormsOf( "pl", { 1, 2, 5, 12, 21, 22 } ) == vector<PluralForm>{ One, Few, Many, Many, Many, Few } );
    CHECK( FormsOf( "cs", { 1, 3, 5, 22 } ) == vector<PluralForm>{ One, Few, Other, Other } );
    CHECK( FormsOf( "ja", { 1, 2 } ) == vector<PluralForm>{ Other, Other } );
    CHECK( PluralFormsOf( "uk" ) == vector<PluralForm>{ One, Few, Many } );
    CHECK( PluralFormsOf( "xx" ) == vector<PluralForm>{ One, Other } );
}

TEST_CASE( "A language's file is named by its code" )
{
    const auto languageOf = []( string_view path ) { return TryLanguageOf( *AssetPath::TryFrom( path ) ); };
    CHECK( languageOf( "texts/ru.lang" ) == "ru" );
    CHECK( languageOf( "pt_br.lang" ) == "pt_br" );
    CHECK_FALSE( languageOf( "texts/russian.lang" ) );
    CHECK_FALSE( languageOf( "texts/RU.lang" ) );
    CHECK_FALSE( languageOf( "texts/ru.json" ) );
    const auto importedMaybe =
        LanguageImporter().mImport( cRussian, Json(), *AssetPath::TryFrom( "texts/russian.lang" ) );
    REQUIRE_FALSE( importedMaybe );
    CHECK( importedMaybe.error() ==
           "texts/russian.lang: a .lang is named by its language's code: ru.lang, en.lang, pt_br.lang" );
}

TEST_CASE( "A mistake in a language's file says where it is and what is wanted" )
{
    CHECK( ErrorOf( R"({ "Menu": "a" })" ) ==
           "1:36: \"Menu\": a key is small letters, digits and _, with dots between its parts: menu.play" );
    CHECK( ErrorOf( R"({ "a": 1 })" ) ==
           R"(1:33: a is a text, or its forms by count - { "one": ..., "other": ... } -, not 1)" );
    CHECK( ErrorOf( R"({ "a": { "one": "x", "many": "z" } })" ) == "1:33: a: no form few (ru has one, few, many)" );
    CHECK( ErrorOf( R"({ "a": { "few": "x" } })", "en" ) == "1:42: a: en has no form few (forms: one, other)" );
    CHECK( ErrorOf( R"({ "a": "x", "a": "y" })" ) == "1:43: a is there twice" );
    CHECK( TryParseLanguage( "{}", "ru" ).error() == "1:1: a language says its version: \"version\": 1" );
    CHECK( TryParseLanguage( R"({ "version": 1, "text": {} })", "ru" ).error() ==
           "1:25: text: not a field (fields: version, name, texts)" );
}

TEST_CASE( "The language is the player's, else the system's, else the project's main one" )
{
    Languages project;
    Localization& texts = *project.mTexts;
    CHECK_FALSE( texts.TryGet( "menu.play" ) );
    texts.Refresh();
    CHECK( texts.Current() == "ru" );
    texts.SetPreferred( { "de_de", "en_us", "ru_ru" } );
    CHECK( texts.Current() == "en" );
    CHECK( texts.TryGet( "menu.play" ) == "Play" );
    texts.Choose( "ru" );
    CHECK( texts.TryGet( "menu.play" ) == "Играть" );
    texts.Choose( "auto" );
    texts.SetPreferred( { "ja" } );
    CHECK( texts.Current() == "ru" );
    // The main one is not there: the first by code.
    texts.SetMain( "fr" );
    CHECK( texts.Current() == "en" );
    // Another country's of the language the player reads.
    project.Write( "texts/pt_br.lang", R"({ "version": 1, "texts": {} })" );
    texts.SetPreferred( { "pt_pt" } );
    texts.Refresh();
    CHECK( texts.Current() == "pt_br" );
    REQUIRE( texts.Languages().size() == 3 );
    CHECK( texts.Languages()[0].mName == "English" );
    // One that does not say its name goes by its code.
    CHECK( texts.Languages()[1].mName == "pt_br" );
}

TEST_CASE( "A text is filled with what it is given, its form by the count" )
{
    Languages project;
    Localization& texts = *project.mTexts;
    texts.Refresh();
    const LogWatch log;
    CHECK( texts.TryGet( "level",
                         vector<LocalizedValue>{ { .mName = "number", .mText = "2", .mNumberMaybe = 2 },
                                                 { .mName = "name", .mText = "{number}", .mNumberMaybe = {} } } ) ==
           "Уровень 2: {number}" );
    CHECK( texts.TryGet( "level" ) == "Уровень {number}: {name}" );
    CHECK( texts.TryGet( "bananas", vector{ Count( 1 ) } ) == "1 банан" );
    CHECK( texts.TryGet( "bananas", vector{ Count( 3 ) } ) == "3 банана" );
    CHECK( texts.TryGet( "bananas", vector{ Count( 5 ) } ) == "5 бананов" );
    CHECK( texts.TryGet( "bananas", vector{ Count( 1.5 ) } ) == "1.5 банана" );
    CHECK( log.Entries().empty() );
    CHECK( texts.TryGet( "bananas" ) );
    CHECK( log.Entries().size() == 1 );
}

TEST_CASE( "A text a language lacks is the main one's, and that is said once" )
{
    Languages project;
    Localization& texts = *project.mTexts;
    texts.Refresh();
    texts.Choose( "en" );
    const LogWatch log;
    CHECK( texts.TryGet( "only_here" ) == "Только тут" );
    CHECK( texts.TryGet( "only_here" ) == "Только тут" );
    CHECK_FALSE( texts.TryGet( "nowhere" ) );
    REQUIRE( log.Entries().size() == 2 );
    CHECK( log.Saw( LogLevel::Warning, { "en.lang: no text \"only_here\", ru's is shown" } ) );
    CHECK( log.Saw( LogLevel::Warning, { "no text \"nowhere\" in en.lang" } ) );
}

TEST_CASE( "Two files of one language are one, and a changed or gone file is followed" )
{
    Languages project;
    Localization& texts = *project.mTexts;
    project.Write( "levels/ru.lang", R"({ "version": 1, "texts": { "garden": "Сад" } })" );
    texts.Refresh();
    CHECK( texts.TryGet( "garden" ) == "Сад" );
    CHECK( texts.TryGet( "menu.play" ) == "Играть" );
    CHECK( texts.Languages().size() == 2 );
    const u64 before = texts.Version();
    texts.Refresh();
    CHECK( texts.Version() == before );
    project.Write( "levels/ru.lang", R"({ "version": 1, "texts": { "garden": "Огород" } })" );
    REQUIRE( project.mScripts.mAssets.TryReload( *AssetPath::TryFrom( "levels/ru.lang" ) ) );
    texts.Refresh();
    CHECK( texts.Version() > before );
    CHECK( texts.TryGet( "garden" ) == "Огород" );
    project.mScripts.mCatalog.Remove( *project.mScripts.mCatalog.TryIdOf( *AssetPath::TryFrom( "texts/en.lang" ) ) );
    texts.Refresh();
    CHECK( texts.Languages().size() == 1 );
}

TEST_CASE( "Scripts ask for texts, set the language, and hear of it - all of them, a paused game's too" )
{
    Languages project;
    ScriptWorld& scripts = project.mScripts;
    const Scope<AudioDevice> audio = AudioDevice::Offline();
    scripts.mApp.AddModule( PlayerSettingsModule( project.mSettings, *audio ) );
    const AssetId asker = scripts.Write( "scripts/asker.luau", R"(
        function on_start( self )
            record( localize( "bananas", { count = 21 } ) .. ", " .. localization.language() )
            record( localize( "level", { number = 3, name = "Сад" } ) )
            for _, language in localization.languages() do
                record( language.code .. " " .. language.name )
            end
            record( table.concat( settings.choices( "language" ), " " ) )
            settings.set( "language", "en" )
            record( localize( "bananas", { count = 21 } ) .. ", " .. localization.language() )
            record( tostring( pcall( localize, "level", { name = true } ) ) )
        end
    )" );
    const AssetId hearer = scripts.Write( "scripts/hearer.luau", R"(
        function on_language_change( self, language )
            record( language .. ": " .. localize( "menu.play" ) )
        end
    )" );
    Scene scene;
    ScriptWorld::Add( scene, "asker", asker );
    ScriptWorld::Add( scene, "hearer", hearer );
    World world( scripts.mApp, std::move( scene ) );
    scripts.Load( world );
    world.Frame( 0.0 );
    world.Frame( 0.0 );
    CHECK( scripts.TakeRecorded() == vector<string>{ "21 банан, ru", "Уровень 3: Сад", "en English", "ru Русский",
                                                     "auto en ru", "21 bananas, en", "false", "en: Play" } );
    world.SetPaused( true );
    REQUIRE( project.mSettings->TrySet( "language", "ru"s ) );
    world.Frame( 1.0 );
    world.Frame( 1.0 );
    CHECK( scripts.TakeRecorded() == vector<string>{ "ru: Играть" } );
    CHECK( project.mSettings->TrySet( "language", "fr"s ).error() == "language is one of auto, en, ru, not fr" );
}

TEST_CASE( "The analyzer takes a text's values as numbers, strings or both, and nothing but a table" )
{
    Languages project;
    ScriptCheck check;
    check.mDeclarations = WriteScriptDeclarations( project.mScripts.mApp, ScriptLabels{} );
    const Importer importer = ScriptImporter( std::move( check ) );
    const auto checks = [&]( string_view call ) {
        const string script = format( "type Self = {{ entity: entity }}\nfunction on_start( self: Self )\n"
                                      "    print( {} )\nend\n",
                                      call );
        const auto importedMaybe = importer.mImport( script, Json(), *AssetPath::TryFrom( "a.luau" ) );
        return importedMaybe ? string() : importedMaybe.error();
    };
    CHECK( checks( "localize( \"a\" )" ) == "" );
    CHECK( checks( "localize( \"a\", { count = 3, total = 5 } )" ) == "" );
    CHECK( checks( "localize( \"a\", { count = 3, name = \"b\" } )" ) == "" );
    CHECK( checks( "localization.languages()[1].name .. localization.language()" ) == "" );
    CHECK_FALSE( checks( "localize( \"a\", 3 )" ).empty() );
    CHECK_FALSE( checks( "localize( 3 )" ).empty() );
}

TEST_CASE( "What the languages lack of the main one is told, a line a lack" )
{
    hmap<string, string> files{ { "texts/ru.lang", string( cRussian ) },
                                { "texts/en.lang",
                                  R"({ "version": 1, "texts": { "menu.play": "Play", "level": "Level {number}",
                              "bananas": { "one": "a banana", "other": "{count} bananas" }, "old": "Old" } })" } };
    AssetCatalog catalog;
    for ( const auto& [path, text] : files )
        catalog.Add( AssetId::Generate(), *AssetPath::TryFrom( path ) );
    const ProjectFiles project = ProjectFiles::InMemory( files );
    CHECK( CompareLanguages( project, catalog, "ru" ) ==
           vector<string>{ "en.lang lacks only_here", "en.lang has old, which ru does not",
                           "en.lang fills other {names} than ru in level" } );
    CHECK( CompareLanguages( project, catalog, "de" ).front() ==
           "project.bubble: language: the project has no de.lang" );
    CHECK( CompareLanguages( project, AssetCatalog(), "" ).empty() );
}
