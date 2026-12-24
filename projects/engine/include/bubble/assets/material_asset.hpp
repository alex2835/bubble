#pragma once
#include "bubble/assets/asset_id.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
class AssetRegistry;

// What a material gives one parameter of its shader: numbers - one for an
// f32, two to four for a vector, a color as picked, in sRGB - or a texture.
struct MaterialValue
{
    vector<f32> mNumbers;
    // Set for a texture, and then the numbers are empty.
    AssetId mTexture;

    friend bool operator==( const MaterialValue&, const MaterialValue& ) = default;
};

// A material as its file has it: a shader and values for its parameters,
// or a base material and only what differs from it - the rest, the shader
// included, comes from the base, as a prefab's instance takes what it does
// not override. A parameter set nowhere has the shader's default.
struct MaterialAsset
{
    // The WGSL with its surface(); none is the engine's standard material.
    // A material with a base takes its base's.
    AssetId mShader;
    AssetId mBase;
    // Drawn from behind too: no faces culled, the back's normal turned.
    opt<bool> mDoubleSided;
    // Drawn after everything opaque, blended by its alpha.
    opt<bool> mTransparent;
    // Opaque where its alpha is this at least, not there at all under it:
    // leaves cut out of an image. 0 cuts nothing; a transparent one is not cut.
    opt<f32> mCutout = {};
    // How far the wind leans the whole of what wears it, by its height over
    // its entity: 0 not at all, 1 as a blade of grass. A tree's bark and its
    // leaves have the same, or they part.
    opt<f32> mSway = {};
    // How its surface trembles in the wind, 0 to 1: leaves.
    opt<f32> mFlutter = {};
    // By the parameter's name, as the shader declares it.
    vector<pair<string, MaterialValue>> mParams;

    friend bool operator==( const MaterialAsset&, const MaterialAsset& ) = default;
};

constexpr string_view cMaterialKind = "material";

// A .mat file and the imported material alike are JSON:
//
//     { "version": 1,
//       "base": { "asset": "5d2a...", "path": "materials/metal.mat" },
//       "double_sided": true, "cutout": 0.5, "sway": 0.1, "flutter": 0.5,
//       "params": { "base_color": [ 0.8, 0.1, 0.1, 1 ], "roughness": 0.3,
//                   "base_color_map": { "asset": "9c41...", "path": "images/rust.png" } } }
//
// An asset is named by its id; the path is for people. The error says
// where and what is wrong.
expected<MaterialAsset, string> TryReadMaterialAsset( string_view text );
string WriteMaterialAsset( const MaterialAsset& material );

// Teaches the registry materials: <id>.material.
void RegisterMaterialLoader( AssetRegistry& registry );
}
