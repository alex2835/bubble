#pragma once
#include "bubble/assets/asset_catalog.hpp"
#include "bubble/import/importer.hpp"

namespace bubble
{
#ifdef BUBBLE_IMPORT_MODELS
// Models into the engine's meshes, kind "model" (bubble/assets/model_asset.hpp):
// .glb, .gltf, .fbx and .obj read by assimp, their nodes' transforms put into
// the vertices, a mesh a material. Each mesh ordered for the GPU's caches by
// meshoptimizer - vertices, overdraw, fetching - and simplified into the
// levels of detail asked for, every level sharing the mesh's vertices. The
// settings, every one may be left out:
//
//     { "lods": [0.5, 0.25],   each level's share of the full mesh's triangles;
//                              a level the simplifier cannot reach ends them
//       "scale": 1,            what positions are multiplied by
//       "root_motion": "Hips", the joint whose travel comes out of the clips
//       "clips_from": [ { "asset": ..., "path": "run.fbx" } ],
//                              files whose clips it plays too, made for
//                              another skeleton or its own: each brought onto
//                              this one's joints by what they are of a body. A
//                              file's one clip with an exporter's name -
//                              "mixamo.com" - goes by the file's
//       "materials": [ { "name": "Body", "material": { "asset": ... } } ] }
//                              the project's material for each the file
//                              names, as TryExtractMaterials writes them
//
// A model is read from its own file alone, for now: a .gltf with its buffers
// in other files is not read - a .glb carries them inside. A model that will
// not read is refused with assimp's reason. A file of clips alone, with no
// mesh, is a model that draws nothing: its skeleton and its clips.
//
// Not on the web, where neither the editor nor the cook runs.
vector<Importer> ModelImporters();
// Where files named by "clips_from" are now, by their ids; without it they
// are where the settings say.
vector<Importer> ModelImporters( const AssetCatalog& catalog );
#endif
}
