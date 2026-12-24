#pragma once
#include "bubble/types/format.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/string.hpp"
#include <assimp/scene.h>

namespace bubble
{
// What a model's file calls a material: what its meshes and the .import's
// "materials" name it by. glTF may leave one unnamed: it goes by its place.
inline string MaterialNameOf( const aiScene& scene, u32 index )
{
    const string name = scene.mMaterials[index]->GetName().C_Str();
    return name.empty() ? format( "material_{}", index + 1 ) : name;
}
}
