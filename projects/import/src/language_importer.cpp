#include "bubble/import/language_importer.hpp"
#include "bubble/localization/language.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/project.hpp"

namespace bubble
{
namespace
{
// "menu.play, menu.quit and 3 more".
string SomeOf( span<const string> keys )
{
    constexpr size_t cShown = 5;
    string text;
    for ( const string& key : keys.first( min( keys.size(), cShown ) ) )
        text += ( text.empty() ? "" : ", " ) + key;
    if ( keys.size() > cShown )
        text += format( " and {} more", keys.size() - cShown );
    return text;
}

vector<string> PlaceholdersOf( const LanguageText& text )
{
    vector<string> names;
    for ( const string& form : text.mForms )
        for ( string& name : PlaceholdersIn( form ) )
            if ( not ranges::contains( names, name ) )
                names.push_back( std::move( name ) );
    ranges::sort( names );
    return names;
}

// A language's texts of all its files, by key.
map<string, LanguageText> TextsOf( const ProjectFiles& files, const AssetCatalog& catalog, string_view language )
{
    map<string, LanguageText> texts;
    for ( const AssetPath& path : catalog.Paths() )
    {
        if ( TryLanguageOf( path ) != language )
            continue;
        const auto sourceMaybe = files.TryRead( path );
        // What does not read is the import's to say.
        const auto assetMaybe =
            sourceMaybe ? TryParseLanguage( *sourceMaybe, language ) : unexpected( sourceMaybe.error() );
        if ( assetMaybe )
            texts.insert( assetMaybe->mTexts.begin(), assetMaybe->mTexts.end() );
    }
    return texts;
}
}

Importer LanguageImporter()
{
    return Importer{
        .mExtension = string( cLanguageExtension ),
        .mKind = string( cLanguageKind ),
        .mVersion = 1,
        .mImport = []( string_view source, const Json&, const AssetPath& path ) -> expected<string, string> {
            const auto languageMaybe = TryLanguageOf( path );
            if ( not languageMaybe )
                return unexpected( format( "{}: a .lang is named by its language's code: ru.lang, en.lang, pt_br.lang",
                                           path.View() ) );
            if ( auto parsedMaybe = TryParseLanguage( source, *languageMaybe ); not parsedMaybe )
                return unexpected( path.String() + ":" + parsedMaybe.error() );
            return string( source );
        },
    };
}

vector<string> CompareLanguages( const ProjectFiles& files, const AssetCatalog& catalog, string_view main )
{
    vector<string> lacks;
    const vector<string> languages = LanguagesIn( catalog );
    if ( not main.empty() and not ranges::contains( languages, main ) )
        lacks.push_back( format( "{}: language: the project has no {}{}", cProjectFile, main, cLanguageExtension ) );
    if ( languages.empty() )
        return lacks;
    const string first = ranges::contains( languages, main ) ? string( main ) : languages.front();
    const map<string, LanguageText> wanted = TextsOf( files, catalog, first );
    for ( const string& language : languages )
    {
        if ( language == first )
            continue;
        const map<string, LanguageText> texts = TextsOf( files, catalog, language );
        vector<string> missing;
        vector<string> alone;
        vector<string> otherwise;
        for ( const auto& [key, text] : wanted )
            if ( const auto found = texts.find( key ); found == texts.end() )
                missing.push_back( key );
            else if ( PlaceholdersOf( found->second ) != PlaceholdersOf( text ) )
                otherwise.push_back( key );
        for ( const auto& [key, text] : texts )
            if ( not wanted.contains( key ) )
                alone.push_back( key );
        if ( not missing.empty() )
            lacks.push_back( format( "{}{} lacks {}", language, cLanguageExtension, SomeOf( missing ) ) );
        if ( not alone.empty() )
            lacks.push_back(
                format( "{}{} has {}, which {} does not", language, cLanguageExtension, SomeOf( alone ), first ) );
        if ( not otherwise.empty() )
            lacks.push_back( format( "{}{} fills other {{names}} than {} in {}", language, cLanguageExtension, first,
                                     SomeOf( otherwise ) ) );
    }
    return lacks;
}
}
