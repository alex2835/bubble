#include "bubble/localization/localization.hpp"
#include "bubble/core/log.hpp"
#include "bubble/game/player_settings.hpp"
#include "bubble/scripts/script_api.hpp"
#include "bubble/scripts/script_module.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
namespace
{
string Filled( const string& text, span<const LocalizedValue> values )
{
    if ( values.empty() or text.find( '{' ) == string::npos )
        return text;
    string filled;
    size_t at = 0;
    while ( at < text.size() )
    {
        const size_t open = text.find( '{', at );
        const size_t close = open == string::npos ? string::npos : text.find( '}', open );
        if ( close == string::npos )
            break;
        const string_view name = string_view( text ).substr( open + 1, close - open - 1 );
        const auto found = ranges::find( values, name, &LocalizedValue::mName );
        filled += text.substr( at, open - at );
        if ( found == values.end() )
        {
            // Not one of ours: the text goes on after the {.
            filled += '{';
            at = open + 1;
            continue;
        }
        filled += found->mText;
        at = close + 1;
    }
    filled += text.substr( at );
    return filled;
}
}

void Localization::SetMain( string language )
{
    mMain = std::move( language );
    Resolve();
}

void Localization::SetPreferred( vector<string> languages )
{
    mPreferred = std::move( languages );
    Resolve();
}

void Localization::Choose( string_view language )
{
    if ( language == mChosen )
        return;
    mChosen = string( language );
    Resolve();
}

void Localization::Refresh()
{
    const AssetCatalog& catalog = mAssets.Catalog();
    const auto gone = [&]( const Source& source ) {
        const auto pathMaybe = catalog.TryPathOf( source.mId );
        return not pathMaybe or TryLanguageOf( *pathMaybe ) != source.mCode;
    };
    if ( catalog.Count() != mCatalogCount or ranges::any_of( mSources, gone ) )
    {
        mCatalogCount = catalog.Count();
        vector<Source> before = exchange( mSources, {} );
        vector<AssetPath> paths = catalog.Paths();
        ranges::sort( paths, {}, &AssetPath::View );
        for ( const AssetPath& path : paths )
        {
            auto codeMaybe = TryLanguageOf( path );
            if ( not codeMaybe )
                continue;
            const AssetId id = *catalog.TryIdOf( path );
#ifdef __EMSCRIPTEN__
            // Fetched: the texts come later, and scripts hear of it.
            auto asset = mAssets.Load<LanguageAsset>( id );
#else
            // Here and now: the first script that starts asks for them.
            auto asset = mAssets.LoadNow<LanguageAsset>( id );
#endif
            mSources.push_back( Source{ .mId = id, .mCode = std::move( *codeMaybe ), .mAsset = std::move( asset ) } );
        }
        const auto same = []( const Source& a, const Source& b ) { return a.mId == b.mId and a.mCode == b.mCode; };
        if ( not ranges::equal( before, mSources, same ) )
            Changed();
    }
    bool moved = false;
    for ( Source& source : mSources )
    {
        const AssetEntryBase& entry = source.mAsset.Entry();
        if ( source.mVersion == entry.Version() and source.mState == entry.State() )
            continue;
        source.mVersion = entry.Version();
        source.mState = entry.State();
        moved = true;
        if ( source.mState == AssetState::Failed )
            LogError( "{}", entry.Error() );
    }
    if ( moved )
        Changed();
}

vector<Localization::Language> Localization::Languages() const
{
    vector<Language> languages;
    for ( const Source& source : mSources )
    {
        auto found = ranges::find( languages, source.mCode, &Language::mCode );
        if ( found == languages.end() )
            found = languages.insert( languages.end(), Language{ .mCode = source.mCode, .mName = {} } );
        if ( const auto assetMaybe = source.mAsset.TryGet(); assetMaybe and found->mName.empty() )
            found->mName = assetMaybe->mName;
    }
    for ( Language& language : languages )
        if ( language.mName.empty() )
            language.mName = language.mCode;
    ranges::sort( languages, {}, &Language::mCode );
    return languages;
}

void Localization::Changed()
{
    ++mVersion;
    mSaid.clear();
    Resolve();
}

void Localization::Resolve()
{
    const auto has = [&]( string_view code ) { return ranges::contains( mSources, code, &Source::mCode ); };
    if ( has( mMain ) )
        mFallback = mMain;
    else
        mFallback = mSources.empty() ? string() : ranges::min( mSources, {}, &Source::mCode ).mCode;
    const auto resolved = [&]() -> string {
        if ( mSources.empty() )
            return {};
        if ( has( mChosen ) )
            return mChosen;
        for ( const string& wanted : mPreferred )
        {
            // Its own country's, then the language at all, then another
            // country's of it.
            if ( has( wanted ) )
                return wanted;
            const string base = wanted.substr( 0, wanted.find( '_' ) );
            if ( has( base ) )
                return base;
            for ( const Source& source : mSources )
                if ( source.mCode.starts_with( base + "_" ) )
                    return source.mCode;
        }
        return mFallback;
    };
    if ( string now = resolved(); now != mCurrent )
    {
        mCurrent = std::move( now );
        ++mVersion;
        mSaid.clear();
    }
}

OptRef<const LanguageText> Localization::TryFind( string_view language, string_view key ) const
{
    for ( const Source& source : mSources )
    {
        const auto assetMaybe = source.mCode == language ? source.mAsset.TryGet() : nullopt;
        if ( not assetMaybe )
            continue;
        if ( const auto found = assetMaybe->mTexts.find( key ); found != assetMaybe->mTexts.end() )
            return found->second;
    }
    return nullopt;
}

void Localization::SayOnce( string_view key, const string& text )
{
    // Still on its way, on the web: not missing yet.
    if ( ranges::contains( mSources, AssetState::Loading, &Source::mState ) )
        return;
    if ( mSaid.emplace( key ).second )
        LogWarning( "{}", text );
}

opt<string> Localization::TryGet( string_view key, span<const LocalizedValue> values )
{
    if ( mSources.empty() )
        return nullopt;
    string_view language = mCurrent;
    auto textMaybe = TryFind( language, key );
    if ( not textMaybe and mFallback != mCurrent )
    {
        language = mFallback;
        textMaybe = TryFind( language, key );
        if ( textMaybe )
            SayOnce( key,
                     format( "{}{}: no text \"{}\", {}'s is shown", mCurrent, cLanguageExtension, key, mFallback ) );
    }
    if ( not textMaybe )
    {
        SayOnce( key, format( "no text \"{}\" in {}{}", key, mCurrent, cLanguageExtension ) );
        return nullopt;
    }
    PluralForm form = PluralForm::Other;
    if ( textMaybe->mCounted )
    {
        const auto count = ranges::find( values, "count", &LocalizedValue::mName );
        if ( count != values.end() and count->mNumberMaybe )
            form = PluralFormOf( language, *count->mNumberMaybe );
        else
            SayOnce( key, format( "text \"{}\" goes by a count: give it {{ count = n }}", key ) );
    }
    return Filled( textMaybe->As( form ), values );
}

// ---- in a world ---------------------------------------------------------------

namespace
{
class LocalizationInWorld final : public Module
{
public:
    LocalizationInWorld( World& world, Ref<Localization> localization, Ref<PlayerSettings> settings )
        : mWorld( world ),
          mLocalization( std::move( localization ) ),
          mSettings( std::move( settings ) )
    {
        Follow();
        mHeard = mLocalization->Version();
        world.GetServices().Add( *mLocalization );
        // Before the UI's own step, which lays the texts out.
        world.AddStep( Phase::Ui, [this]( f32 ) {
            Follow();
            if ( mHeard == mLocalization->Version() )
                return;
            mHeard = mLocalization->Version();
            mWorld.GetScene().ForEach<Script>( [&]( Entity entity, const Script& ) {
                mWorld.GetEvents().Emit( ScriptCall{ entity, "on_language_change"_n, { mLocalization->Current() } } );
            } );
        } );
    }

private:
    void Follow()
    {
        mLocalization->Refresh();
        mSettings->SetLanguages( LanguageCodes() );
        mLocalization->Choose( mSettings->Choice( "language" ) );
    }

    vector<string> LanguageCodes() const
    {
        vector<string> codes;
        for ( Localization::Language& language : mLocalization->Languages() )
            codes.push_back( std::move( language.mCode ) );
        return codes;
    }

    World& mWorld;
    Ref<Localization> mLocalization;
    Ref<PlayerSettings> mSettings;
    u64 mHeard = 0;
};

vector<LocalizedValue> ValuesOf( const LuaValue& table )
{
    vector<LocalizedValue> values;
    if ( table.Kind() == LuaKind::Nil )
        return values;
    const auto tableMaybe = table.TryAs<LuaTable>();
    if ( not tableMaybe )
        throw LuaError( format( "localize: the values are a table - {{ count = 3 }} -, not {}", table.Describe() ) );
    for ( const auto& [name, value] : tableMaybe->Pairs() )
    {
        const auto nameMaybe = name.TryAs<string>();
        if ( not nameMaybe )
            throw LuaError( format( "localize: a value goes by its name in the text, not {}", name.Describe() ) );
        // A number, first: a string that looks like one stays a string.
        if ( value.Kind() == LuaKind::Number )
        {
            const f64 number = *value.TryAs<f64>();
            values.push_back(
                LocalizedValue{ .mName = *nameMaybe, .mText = format( "{:.14g}", number ), .mNumberMaybe = number } );
        }
        else if ( value.Kind() == LuaKind::String )
            values.push_back(
                LocalizedValue{ .mName = *nameMaybe, .mText = *value.TryAs<string>(), .mNumberMaybe = {} } );
        else
            throw LuaError( format( "localize: {} is a string or a number, not {}", *nameMaybe, value.Describe() ) );
    }
    return values;
}

void ScriptsOfLocalization( ScriptApi& api, const Ref<Localization>& localization, const Ref<PlayerSettings>& settings )
{
    // The language as the settings have it this moment: a script that sets it
    // asks for texts in the next line.
    const auto now = [localization, settings]() -> Localization& {
        localization->Choose( settings->Choice( "language" ) );
        return *localization;
    };
    api.AddGlobals(
        [now]( LuaState& lua, World& ) {
            lua.Globals()["localize"] = [now]( const string& key, const LuaValue& values ) {
                return now().TryGet( key, ValuesOf( values ) ).value_or( key );
            };
            LuaTable table = lua.NewTable();
            table["language"] = [now]() { return now().Current(); };
            table["languages"] = [&lua, now]() {
                LuaTable list = lua.NewTable();
                for ( const Localization::Language& language : now().Languages() )
                {
                    LuaTable entry = lua.NewTable();
                    entry["code"] = language.mCode;
                    entry["name"] = language.mName;
                    list.Append( entry );
                }
                return list;
            };
            lua.Globals()["localization"] = table;
        },
        // {}, any table: one of numbers alone would not pass for one of numbers
        // and strings. The values are checked as it is called.
        "declare function localize(key: string, values: {}?): string\n"
        "declare localization: {\n"
        "    language: () -> string,\n"
        "    languages: () -> { { code: string, name: string } },\n"
        "}\n" );
    api.AddCallback( "on_language_change", "on_language_change( self, language: string )" );
}
}

ModuleType LocalizationModule( Ref<Localization> localization, Ref<PlayerSettings> settings )
{
    return ModuleType{
        .mName = "localization",
        .mDescribe = []( Reflection&, ComponentTypes& ) {},
        .mCreate = [localization, settings]( World& world ) -> Scope<Module> {
            return CreateScope<LocalizationInWorld>( world, localization, settings );
        },
        .mScripts = [localization,
                     settings]( ScriptApi& api ) { ScriptsOfLocalization( api, localization, settings ); },
        .mInEditor = true,
    };
}
}
