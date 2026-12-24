#pragma once
#include "bubble/import/project_files.hpp"

namespace bubble
{
// What taking a model's materials out made: the files, new ones, and what a
// person should know - a texture that is nowhere to be found.
struct ExtractedMaterials
{
    vector<AssetPath> mWritten;
    vector<string> mNotes;
    // How many materials the model has, whether made now or before.
    size_t mCount = 0;
};

// The materials a model's file describes - .glb, .gltf, .fbx, .obj with its
// .mtl - as the project's own: a .mat each in "<model>_materials" beside it,
// of the standard material, the textures packed in the file written there
// too, those beside it found in the project by their names. The model's
// .import then names them - "materials", by the names in the file -, so every
// model component draws with them where it chooses none of its own.
//
// Nothing there is written over: a .mat made before, and changed since, is
// kept and linked again. Images of data - normals, roughness - are set to
// import as such, unless their .import says.
//
// Not on the web, where models are not imported.
expected<ExtractedMaterials, string> TryExtractMaterials( const ProjectFiles& files, const AssetPath& model );

// Whether the model's .import says what its materials are: they were taken
// out, or chosen by hand.
bool HasMaterials( const ProjectFiles& files, const AssetPath& model );
}
