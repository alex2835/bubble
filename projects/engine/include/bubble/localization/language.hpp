#pragma once
#include "bubble/assets/asset_catalog.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
class AssetRegistry;

constexpr string_view cLanguageKind = "language";
constexpr string_view cLanguageExtension = ".lang";

// Which form of a text goes with a count, as Unicode's CLDR names them: a
// language has a few of the four. English says "1 duck" and "2 ducks", one
// and other; Russian needs one, few and many.
enum class PluralForm : u8
{
    One,
    Few,
    Many,
    Other,
};
constexpr size_t cPluralForms = 4;
constexpr array<string_view, cPluralForms> cPluralFormNames{ "one", "few", "many", "other" };

// The form `count` takes in the language: the languages of Europe and East
// Asia by their own rules, English's for one not known here.
PluralForm PluralFormOf( string_view language, f64 count );
// The forms a text with a count needs in it.
vector<PluralForm> PluralFormsOf( string_view language );

// A text of a language: one for any count, or one a form.
struct LanguageText
{
    // By PluralForm; a text that is one alone is its Other.
    array<string, cPluralForms> mForms;
    bool mCounted = false;

    // The form asked for, or the nearest the text has.
    const string& As( PluralForm form ) const;
};

// A language's texts by their keys, from a .lang file named by the language's
// code: texts/ru.lang, texts/pt_br.lang. JSON:
//
//     {
//       "version": 1,
//       "name": "Русский",
//       "texts": {
//         "menu.play": "Играть",
//         "menu.level": "Уровень {number}",
//         "bananas": { "one": "{count} банан", "few": "{count} банана", "many": "{count} бананов" }
//       }
//     }
//
// A key is snake_case, dots between its parts. {number} is filled with what
// whoever asks gives by that name; {count} chooses the form too. A language
// may be in several files, in folders of their own.
struct LanguageAsset
{
    // As the language calls itself, for a player to choose by; may be empty.
    string mName;
    hmap<string, LanguageText> mTexts;
};

// The language a file is of, by its name: "ru" for texts/ru.lang. Nothing
// for a name that is no language's code - two or three small letters, a
// country or a script after a _.
opt<string> TryLanguageOf( const AssetPath& path );
bool IsLanguageCode( string_view text );
// Every language the catalog has a file of, in the codes' order.
vector<string> LanguagesIn( const AssetCatalog& catalog );

// The error says where and what, as Json's do; forms are checked against
// the language's.
expected<LanguageAsset, string> TryParseLanguage( string_view text, string_view language );

// The names in {} of a text, in order, each once.
vector<string> PlaceholdersIn( string_view text );

// Teaches the registry languages: <id>.language in the import cache.
void RegisterLanguageLoader( AssetRegistry& registry );
}
