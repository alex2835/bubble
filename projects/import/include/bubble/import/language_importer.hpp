#pragma once
#include "bubble/assets/asset_catalog.hpp"
#include "bubble/import/importer.hpp"
#include "bubble/import/project_files.hpp"

namespace bubble
{
// .lang, kind "language": the file as it is, once it reads as a language's
// texts (bubble/localization/language.hpp) and its name is the language's
// code.
Importer LanguageImporter();

// What the project's languages lack of its main one - `main`, or the first
// when that is empty -: texts missing, texts nothing else has, a {name} in
// one and not in the other. A line a language and a kind of lack.
vector<string> CompareLanguages( const ProjectFiles& files, const AssetCatalog& catalog, string_view main );
}
