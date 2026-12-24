#pragma once
#include "bubble/assets/asset_registry.hpp"
#include "bubble/localization/language.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/world/module.hpp"

namespace bubble
{
class PlayerSettings;

// The player's choice that is none: the system's language, if the game has it.
constexpr string_view cAutoLanguage = "auto";

// What a text's {name} is filled with; a number may choose its form too.
struct LocalizedValue
{
    string mName;
    string mText;
    opt<f64> mNumberMaybe;
};

// The game's texts in the language it is played in: every .lang of the
// project, by key. One a process, outliving its worlds, whose UI and scripts
// it answers. The language is the player's choice, else the first of the
// system's the project has, else the project's main one; a text it lacks is
// the main one's. Follows the files: one that appears, changes or goes is
// seen by the next Refresh.
class Localization
{
public:
    struct Language
    {
        string mCode;
        // As it calls itself; its code when it does not.
        string mName;
    };

    // The registry outlives it.
    explicit Localization( AssetRegistry& assets ) : mAssets( assets ) {}

    // project.bubble's "language"; empty for none said: the first by code.
    void SetMain( string language );
    // The system's, the most wanted first: "ru_ru", "en".
    void SetPreferred( vector<string> languages );
    // The player's: a code, or cAutoLanguage.
    void Choose( string_view language );
    // The project's files looked at again. Cheap when nothing changed: every
    // frame calls it.
    void Refresh();

    // By code. Empty for a project with no .lang: then keys mean nothing.
    vector<Language> Languages() const;
    // The code of the language in use; empty with none.
    const string& Current() const { return mCurrent; }
    // Grows when what TryGet answers may have changed.
    u64 Version() const { return mVersion; }

    // The text of `key`, its {names} filled - one with no value stays as it
    // is. Nothing when neither language has it; that, and one only the main
    // language has, is logged, once.
    opt<string> TryGet( string_view key, span<const LocalizedValue> values = {} );

private:
    struct Source
    {
        AssetId mId;
        string mCode;
        AssetRef<LanguageAsset> mAsset;
        u32 mVersion = 0;
        AssetState mState = AssetState::Loading;
    };

    void Resolve();
    void Changed();
    OptRef<const LanguageText> TryFind( string_view language, string_view key ) const;
    void SayOnce( string_view key, const string& text );

    AssetRegistry& mAssets;
    string mMain;
    vector<string> mPreferred;
    string mChosen{ cAutoLanguage };
    // By path, so which of two files says a key does not depend on chance.
    vector<Source> mSources;
    size_t mCatalogCount = 0;
    string mCurrent;
    // Whose text stands in for one the current language lacks.
    string mFallback;
    u64 mVersion = 0;
    hset<string> mSaid;
};

// The texts in a world: ui_text.key, and scripts' localize( key, values ),
// localization.language(), languages() and on_language_change. Its language is
// the settings' "language", which takes the project's languages from here.
ModuleType LocalizationModule( Ref<Localization> localization, Ref<PlayerSettings> settings );
}
