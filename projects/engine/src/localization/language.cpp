#include "bubble/localization/language.hpp"
#include "bubble/assets/asset_registry.hpp"
#include "bubble/data/json.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"

namespace bubble
{
namespace
{
constexpr i32 cLanguageVersion = 1;

// How a language chooses a form, after CLDR's plural rules.
enum class PluralRule : u8
{
    English,
    French,
    None,
    EastSlavic,
    SouthSlavic,
    Polish,
    Czech,
    Lithuanian,
    Romanian,
};

// The code without its country: "pt" of "pt_br".
string_view BaseOf( string_view language )
{
    return language.substr( 0, language.find( '_' ) );
}

PluralRule RuleOf( string_view language )
{
    const string_view base = BaseOf( language );
    const auto among = [&]( std::initializer_list<string_view> codes ) { return ranges::contains( codes, base ); };
    if ( among( { "ja", "zh", "ko", "vi", "th", "id", "ms", "lo", "my" } ) )
        return PluralRule::None;
    if ( among( { "fr", "hy" } ) or ( base == "pt" and language != "pt_pt" ) )
        return PluralRule::French;
    if ( among( { "ru", "uk", "be" } ) )
        return PluralRule::EastSlavic;
    if ( among( { "sr", "hr", "bs" } ) )
        return PluralRule::SouthSlavic;
    if ( among( { "pl" } ) )
        return PluralRule::Polish;
    if ( among( { "cs", "sk" } ) )
        return PluralRule::Czech;
    if ( among( { "lt" } ) )
        return PluralRule::Lithuanian;
    if ( among( { "ro" } ) )
        return PluralRule::Romanian;
    return PluralRule::English;
}

unexpected<string> Fail( const Json& at, string_view what )
{
    return unexpected( format( "{}: {}", at.Where(), what ) );
}

bool SmallLetter( char character )
{
    return character >= 'a' and character <= 'z';
}

bool Digit( char character )
{
    return character >= '0' and character <= '9';
}

bool IsKey( string_view key )
{
    return not key.empty() and key.front() != '.' and key.back() != '.' and key.find( ".." ) == string_view::npos and
           ranges::all_of( key, []( char character ) {
               return SmallLetter( character ) or Digit( character ) or character == '_' or character == '.';
           } );
}

string FormNames( span<const PluralForm> forms )
{
    string names;
    for ( const PluralForm form : forms )
        names += ( names.empty() ? "" : ", " ) + string( cPluralFormNames[static_cast<size_t>( form )] );
    return names;
}

expected<LanguageText, string> TryText( const Json& value, string_view key, string_view language )
{
    LanguageText text;
    if ( const auto wholeMaybe = value.TryAs<string>() )
    {
        text.mForms[static_cast<size_t>( PluralForm::Other )] = *wholeMaybe;
        return text;
    }
    const auto formsMaybe = value.TryAs<Json::Object>();
    if ( not formsMaybe )
        return Fail( value,
                     format( "{} is a text, or its forms by count - {{ \"one\": ..., \"other\": ... }} -, not {}", key,
                             value.Describe() ) );
    text.mCounted = true;
    const vector<PluralForm> needed = PluralFormsOf( language );
    vector<PluralForm> given;
    for ( const Json::Member& member : *formsMaybe )
    {
        const auto found = ranges::find( cPluralFormNames, string_view( member.mKey ) );
        const auto formMaybe = member.mValue.TryAs<string>();
        const auto form = static_cast<PluralForm>( found - cPluralFormNames.begin() );
        // Other stands for a fraction where the language has no use for it
        // else.
        if ( found == cPluralFormNames.end() or ( form != PluralForm::Other and not ranges::contains( needed, form ) ) )
            return Fail( member.mValue, format( "{}: {} has no form {} (forms: {})", key, language, member.mKey,
                                                FormNames( needed ) ) );
        if ( not formMaybe )
            return Fail( member.mValue, format( "{}.{} is text, not {}", key, member.mKey, member.mValue.Describe() ) );
        text.mForms[static_cast<size_t>( form )] = *formMaybe;
        given.push_back( form );
    }
    for ( const PluralForm form : needed )
        if ( not ranges::contains( given, form ) )
            return Fail( value,
                         format( "{}: no form {} ({} has {})", key, cPluralFormNames[static_cast<size_t>( form )],
                                 language, FormNames( needed ) ) );
    return text;
}
}

PluralForm PluralFormOf( string_view language, f64 count )
{
    const f64 size = abs( count );
    const PluralRule rule = RuleOf( language );
    if ( rule == PluralRule::None )
        return PluralForm::Other;
    // French counts all under two as one: "1,5 kilo".
    if ( rule == PluralRule::French )
        return size < 2.0 ? PluralForm::One : PluralForm::Other;
    if ( size != floor( size ) )
        return PluralForm::Other;
    const u32 ten = static_cast<u32>( fmod( size, 10.0 ) );
    const u32 hundred = static_cast<u32>( fmod( size, 100.0 ) );
    const bool teen = hundred >= 11 and hundred <= 14;
    switch ( rule )
    {
        case PluralRule::EastSlavic:
        case PluralRule::SouthSlavic:
            if ( ten == 1 and not teen )
                return PluralForm::One;
            if ( ten >= 2 and ten <= 4 and not teen )
                return PluralForm::Few;
            return rule == PluralRule::EastSlavic ? PluralForm::Many : PluralForm::Other;
        case PluralRule::Polish:
            if ( size == 1.0 )
                return PluralForm::One;
            return ten >= 2 and ten <= 4 and not teen ? PluralForm::Few : PluralForm::Many;
        case PluralRule::Czech:
            if ( size == 1.0 )
                return PluralForm::One;
            return size >= 2.0 and size <= 4.0 ? PluralForm::Few : PluralForm::Other;
        case PluralRule::Lithuanian:
            if ( hundred >= 11 and hundred <= 19 )
                return PluralForm::Other;
            return ten == 1 ? PluralForm::One : ten >= 2 ? PluralForm::Few : PluralForm::Other;
        case PluralRule::Romanian:
            if ( size == 1.0 )
                return PluralForm::One;
            return size == 0.0 or ( hundred >= 1 and hundred <= 19 ) ? PluralForm::Few : PluralForm::Other;
        case PluralRule::English:
        case PluralRule::French:
        case PluralRule::None: break;
    }
    return size == 1.0 ? PluralForm::One : PluralForm::Other;
}

vector<PluralForm> PluralFormsOf( string_view language )
{
    using enum PluralForm;
    switch ( RuleOf( language ) )
    {
        case PluralRule::None: return { Other };
        case PluralRule::EastSlavic:
        case PluralRule::Polish: return { One, Few, Many };
        case PluralRule::SouthSlavic:
        case PluralRule::Czech:
        case PluralRule::Lithuanian:
        case PluralRule::Romanian: return { One, Few, Other };
        case PluralRule::English:
        case PluralRule::French: break;
    }
    return { One, Other };
}

const string& LanguageText::As( PluralForm form ) const
{
    // A fraction in a Slavic language takes few's: "1,5 банана".
    for ( const PluralForm one : { form, PluralForm::Other, PluralForm::Few, PluralForm::Many, PluralForm::One } )
        if ( const string& text = mForms[static_cast<size_t>( one )]; not text.empty() )
            return text;
    return mForms[static_cast<size_t>( form )];
}

bool IsLanguageCode( string_view text )
{
    const string_view base = BaseOf( text );
    if ( base.size() < 2 or base.size() > 3 or not ranges::all_of( base, SmallLetter ) )
        return false;
    if ( base.size() == text.size() )
        return true;
    const string_view region = text.substr( base.size() + 1 );
    return region.size() >= 2 and region.size() <= 4 and
           ranges::all_of( region, []( char character ) { return SmallLetter( character ) or Digit( character ); } );
}

opt<string> TryLanguageOf( const AssetPath& path )
{
    string_view name = path.View();
    if ( not name.ends_with( cLanguageExtension ) )
        return nullopt;
    name.remove_suffix( cLanguageExtension.size() );
    // npos + 1 is the start.
    name = name.substr( name.rfind( '/' ) + 1 );
    if ( not IsLanguageCode( name ) )
        return nullopt;
    return string( name );
}

vector<string> LanguagesIn( const AssetCatalog& catalog )
{
    vector<string> languages;
    for ( const AssetPath& path : catalog.Paths() )
        if ( auto languageMaybe = TryLanguageOf( path );
             languageMaybe and not ranges::contains( languages, *languageMaybe ) )
            languages.push_back( std::move( *languageMaybe ) );
    ranges::sort( languages );
    return languages;
}

expected<LanguageAsset, string> TryParseLanguage( string_view text, string_view language )
{
    const auto jsonMaybe = Json::TryParse( text );
    if ( not jsonMaybe )
        return unexpected( jsonMaybe.error() );
    const auto fileMaybe = jsonMaybe->TryAs<Json::Object>();
    if ( not fileMaybe )
        return Fail( *jsonMaybe, format( "a language is a JSON object, not {}", jsonMaybe->Describe() ) );
    LanguageAsset asset;
    bool versioned = false;
    for ( const Json::Member& member : *fileMaybe )
    {
        if ( member.mKey == "version" )
        {
            const auto versionMaybe = member.mValue.TryAs<f64>();
            if ( not versionMaybe or *versionMaybe != cLanguageVersion )
                return Fail( member.mValue, format( "version: this engine reads version {}, not {}", cLanguageVersion,
                                                    member.mValue.Describe() ) );
            versioned = true;
        }
        else if ( member.mKey == "name" )
        {
            const auto nameMaybe = member.mValue.TryAs<string>();
            if ( not nameMaybe )
                return Fail( member.mValue, format( "name is text, not {}", member.mValue.Describe() ) );
            asset.mName = *nameMaybe;
        }
        else if ( member.mKey == "texts" )
        {
            const auto textsMaybe = member.mValue.TryAs<Json::Object>();
            if ( not textsMaybe )
                return Fail( member.mValue,
                             format( "texts is an object of key: text, not {}", member.mValue.Describe() ) );
            for ( const Json::Member& entry : *textsMaybe )
            {
                if ( not IsKey( entry.mKey ) )
                    return Fail( entry.mValue,
                                 format( "\"{}\": a key is small letters, digits and _, with dots between "
                                         "its parts: menu.play",
                                         entry.mKey ) );
                auto readMaybe = TryText( entry.mValue, entry.mKey, language );
                if ( not readMaybe )
                    return unexpected( std::move( readMaybe.error() ) );
                if ( not asset.mTexts.try_emplace( entry.mKey, std::move( *readMaybe ) ).second )
                    return Fail( entry.mValue, format( "{} is there twice", entry.mKey ) );
            }
        }
        else
            return Fail( member.mValue, format( "{}: not a field (fields: version, name, texts)", member.mKey ) );
    }
    if ( not versioned )
        return Fail( *jsonMaybe, "a language says its version: \"version\": 1" );
    return asset;
}

vector<string> PlaceholdersIn( string_view text )
{
    vector<string> names;
    for ( size_t open = text.find( '{' ); open != string_view::npos; open = text.find( '{', open + 1 ) )
    {
        const size_t close = text.find( '}', open );
        if ( close == string_view::npos )
            break;
        const string_view name = text.substr( open + 1, close - open - 1 );
        if ( IsKey( name ) and name.find( '.' ) == string_view::npos and not ranges::contains( names, name ) )
            names.emplace_back( name );
    }
    ranges::sort( names );
    return names;
}

void RegisterLanguageLoader( AssetRegistry& registry )
{
    registry.RegisterLoader<LanguageAsset>( cLanguageKind, []( string_view bytes, const AssetPath& path ) {
        return TryParseLanguage( bytes, TryLanguageOf( path ).value_or( string() ) );
    } );
}
}
