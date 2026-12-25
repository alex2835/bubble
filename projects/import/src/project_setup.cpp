#include "bubble/import/project_setup.hpp"
#include "bubble/import/animation_graph_importer.hpp"
#include "bubble/import/font_importer.hpp"
#include "bubble/import/language_importer.hpp"
#include "bubble/import/material_importers.hpp"
#include "bubble/import/model_importer.hpp"
#include "bubble/import/prefab_importer.hpp"
#include "bubble/import/sound_importers.hpp"
#include "bubble/import/terrain_importer.hpp"
#include "bubble/import/texture_importer.hpp"

namespace bubble
{
void AddEngineImporters( ProjectAssets& project, App& app, ScriptCheck check )
{
    // Models and fonts are imported where their libraries are built: not on the web.
    vector<vector<Importer>> groups{ TextureImporters( app.GetJobs() ), SoundImporters() };
#ifdef BUBBLE_IMPORT_MODELS
    groups.push_back( ModelImporters( project.GetCatalog() ) );
#endif
    for ( vector<Importer>& group : groups )
        for ( Importer& importer : group )
            project.AddImporter( std::move( importer ) );
    project.AddImporter( ShaderImporter() );
    project.AddImporter( MaterialImporter() );
    project.AddImporter( PrefabImporter( app.GetComponentTypes(), project.GetCatalog() ) );
    project.AddImporter( ScriptImporter( std::move( check ) ) );
    project.AddImporter( AnimationGraphImporter() );
    project.AddImporter( LanguageImporter() );
    project.AddImporter( TerrainImporter() );
#ifdef BUBBLE_IMPORT_FONTS
    project.AddImporter( FontImporter( ".ttf" ) );
    project.AddImporter( FontImporter( ".otf" ) );
#endif
}
}
