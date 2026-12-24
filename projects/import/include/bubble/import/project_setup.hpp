#pragma once
#include "bubble/game/engine_setup.hpp"
#include "bubble/import/project_assets.hpp"
#include "bubble/import/script_importer.hpp"
#include "bubble/world/app.hpp"

// What the tools that open a project's folder - bubble_runner, bubble_cook, the
// editor - set up alike, besides what a game does (engine_setup.hpp), so they
// never differ in what a project is.
namespace bubble
{
// Every importer the engine has, for the project's sources: textures,
// models, sounds, shaders, materials, prefabs, scripts - checked as `check`
// says -, animation graphs, fonts. The App's modules are added already: its
// component types are what prefabs are checked against.
void AddEngineImporters( ProjectAssets& project, const App& app, ScriptCheck check );
}
