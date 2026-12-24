// A model's materials taken out of its file as the project's own: .mat
// files of the standard material, their images found or unpacked, the
// model's .import naming them, the model imported with them.
#include "bubble/import/model_materials.hpp"
#ifdef BUBBLE_IMPORT_MODELS
#include "bubble/assets/material_asset.hpp"
#include "bubble/assets/model_asset.hpp"
#include "bubble/data/png.hpp"
#include "bubble/import/import_file.hpp"
#include "bubble/import/model_importer.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
constexpr string_view cSign = R"(mtllib sign.mtl
v 0 0 0
v 1 0 0
v 0 1 0
v 1 1 0
vt 0 0
usemtl Red Paint
f 1/1 2/1 3/1
usemtl glass
f 2/1 4/1 3/1
)";

constexpr string_view cSignMtl = R"(newmtl Red Paint
Kd 1 0.5 0.25
map_Kd C:\work\textures\Rust.PNG
norm rust_normal.png
map_Ke C:\work\textures\Rust.PNG
Ks 0 0 0
newmtl glass
Kd 0.5 0.5 1
Ks 0.5 0.5 0.5
Ns 30
d 0.25
)";

string Pixel()
{
    return EncodePng( array<u8, 4>{ 90, 160, 255, 255 }, ivec2( 1, 1 ) );
}

// One triangle of a material whose color image is packed in the file, the
// factors in linear light.
string PackedGlb( string_view alpha = R"("alphaMode": "OPAQUE")" )
{
    string bin;
    for ( const f32 value : { 0.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 1.0f, 0.0f } )
        bin.append( reinterpret_cast<const char*>( &value ), 4 );
    const string png = Pixel();
    const size_t imageAt = bin.size();
    bin += png;
    string text = format(
        R"({{ "asset": {{ "version": "2.0" }}, "scene": 0, "scenes": [ {{ "nodes": [ 0 ] }} ],
  "nodes": [ {{ "mesh": 0 }} ],
  "meshes": [ {{ "primitives": [ {{ "attributes": {{ "POSITION": 0 }}, "material": 0 }} ] }} ],
  "materials": [ {{ "doubleSided": true, {}, "emissiveFactor": [ 1, 0, 0 ],
      "pbrMetallicRoughness": {{ "baseColorFactor": [ 0.21404, 1, 1, 1 ], "metallicFactor": 0.75,
          "baseColorTexture": {{ "index": 0 }}, "metallicRoughnessTexture": {{ "index": 1 }} }} }} ],
  "textures": [ {{ "source": 0 }}, {{ "source": 1 }} ],
  "images": [ {{ "bufferView": 1, "mimeType": "image/png", "name": "Paint" }},
              {{ "bufferView": 1, "mimeType": "image/png" }} ],
  "buffers": [ {{ "byteLength": {} }} ],
  "bufferViews": [ {{ "buffer": 0, "byteOffset": 0, "byteLength": 36 }},
                   {{ "buffer": 0, "byteOffset": {}, "byteLength": {} }} ],
  "accessors": [ {{ "bufferView": 0, "componentType": 5126, "type": "VEC3", "count": 3,
                    "min": [ 0, 0, 0 ], "max": [ 1, 1, 0 ] }} ] }})",
        alpha, bin.size(), imageAt, png.size() );
    text.resize( ( text.size() + 3 ) / 4 * 4, ' ' );
    bin.resize( ( bin.size() + 3 ) / 4 * 4, '\0' );
    string glb;
    const auto put = [&]( u32 value ) { glb.append( reinterpret_cast<const char*>( &value ), 4 ); };
    put( 0x46546C67 );
    put( 2 );
    put( static_cast<u32>( 12 + 8 + text.size() + 8 + bin.size() ) );
    put( static_cast<u32>( text.size() ) );
    put( 0x4E4F534A );
    glb += text;
    put( static_cast<u32>( bin.size() ) );
    put( 0x004E4942 );
    glb += bin;
    return glb;
}

struct Project
{
    hmap<string, string> mFiles;

    ExtractedMaterials Extract( string_view model )
    {
        auto madeMaybe = TryExtractMaterials( ProjectFiles::InMemory( mFiles ), *AssetPath::TryFrom( model ) );
        REQUIRE_MESSAGE( madeMaybe, madeMaybe.error() );
        return std::move( *madeMaybe );
    }

    MaterialAsset Material( const string& path )
    {
        REQUIRE_MESSAGE( mFiles.contains( path ), path );
        auto materialMaybe = TryReadMaterialAsset( mFiles.at( path ) );
        REQUIRE_MESSAGE( materialMaybe, materialMaybe.error() );
        return std::move( *materialMaybe );
    }

    ImportFile Import( const string& path )
    {
        REQUIRE_MESSAGE( mFiles.contains( path + ".import" ), path );
        return *TryParseImportFile( mFiles.at( path + ".import" ) );
    }

    ModelAsset Model( const string& path )
    {
        const AssetPath assetPath = *AssetPath::TryFrom( path );
        const vector<Importer> importers = ModelImporters();
        const auto importer = ranges::find( importers, assetPath.Extension(), &Importer::mExtension );
        const auto importedMaybe = importer->mImport( mFiles.at( path ), Import( path ).mSettings, assetPath );
        REQUIRE_MESSAGE( importedMaybe, importedMaybe.error() );
        return *TryReadModelAsset( importedMaybe->mBytes );
    }
};

opt<MaterialValue> TryParam( const MaterialAsset& material, string_view name )
{
    for ( const auto& [param, value] : material.mParams )
        if ( param == name )
            return value;
    return nullopt;
}
}

TEST_CASE( "An OBJ's materials become .mat files, their images found in the project by name, its meshes theirs" )
{
    Project project{ { { "props/sign.obj", string( cSign ) },
                       { "props/sign.mtl", string( cSignMtl ) },
                       { "images/rust.png", Pixel() },
                       { "props/rust_normal.png", Pixel() } } };
    CHECK_FALSE( HasMaterials( ProjectFiles::InMemory( project.mFiles ), *AssetPath::TryFrom( "props/sign.obj" ) ) );
    const ExtractedMaterials made = project.Extract( "props/sign.obj" );
    CHECK( made.mCount == 2 );
    CHECK( made.mNotes.empty() );
    CHECK( HasMaterials( ProjectFiles::InMemory( project.mFiles ), *AssetPath::TryFrom( "props/sign.obj" ) ) );

    const MaterialAsset paint = project.Material( "props/sign_materials/red_paint.mat" );
    CHECK( TryParam( paint, "base_color" )->mNumbers == vector<f32>{ 1.0f, 0.5f, 0.25f, 1.0f } );
    CHECK( TryParam( paint, "base_color_map" )->mTexture == project.Import( "images/rust.png" ).mId );
    CHECK( TryParam( paint, "normal_map" )->mTexture == project.Import( "props/rust_normal.png" ).mId );
    // Normals are data; a color is not.
    CHECK( project.Import( "props/rust_normal.png" ).mSettings.TryFind( "srgb" ) );
    CHECK_FALSE( project.Import( "images/rust.png" ).mSettings.TryFind( "srgb" ) );
    CHECK_FALSE( paint.mTransparent );
    // No highlight is matte; the color's image again over black does not glow.
    CHECK( TryParam( paint, "roughness" )->mNumbers[0] == 1.0f );
    CHECK_FALSE( TryParam( paint, "emissive_map" ) );
    const MaterialAsset glass = project.Material( "props/sign_materials/glass.mat" );
    CHECK( glass.mTransparent == true );
    CHECK( TryParam( glass, "base_color" )->mNumbers[3] == 0.25f );
    CHECK( TryParam( glass, "roughness" )->mNumbers[0] == 0.5f );

    // Imported, each mesh has the project's material for its own.
    const ModelAsset model = project.Model( "props/sign.obj" );
    REQUIRE( model.mMeshes.size() == 2 );
    for ( const ModelMesh& mesh : model.mMeshes )
        CHECK( mesh.mMaterialId == project
                                       .Import( mesh.mMaterial == "glass" ? "props/sign_materials/glass.mat"
                                                                          : "props/sign_materials/red_paint.mat" )
                                       .mId );
}

TEST_CASE( "Taken out again, a material changed since stays, and what the .import chose of others too" )
{
    Project project{ { { "sign.obj", string( cSign ) }, { "sign.mtl", string( cSignMtl ) } } };
    const ExtractedMaterials made = project.Extract( "sign.obj" );
    CHECK( made.mWritten.size() == 2 );
    // Both of the paint's images are nowhere.
    REQUIRE( made.mNotes.size() == 2 );
    CHECK( made.mNotes[0] ==
           "sign.obj: its image Rust.PNG is not in the project: add it and choose it in the material" );
    const AssetId before = project.Import( "sign_materials/glass.mat" ).mId;
    const string changed = R"({ "version": 1, "params": { "roughness": 0.125 } })";
    project.mFiles["sign_materials/glass.mat"] = changed;

    CHECK( project.Extract( "sign.obj" ).mWritten.empty() );
    CHECK( project.mFiles.at( "sign_materials/glass.mat" ) == changed );
    CHECK( project.Import( "sign_materials/glass.mat" ).mId == before );
}

TEST_CASE( "Images packed in a .glb are unpacked beside its materials, its linear colors as they are picked" )
{
    Project project{ { { "models/Robot.glb", PackedGlb() } } };
    const ExtractedMaterials made = project.Extract( "models/Robot.glb" );
    CHECK( made.mCount == 1 );
    CHECK( made.mNotes.empty() );
    const string folder = "models/robot_materials/";
    // Unnamed in the file, it goes by its place.
    const MaterialAsset material = project.Material( folder + "material_1.mat" );
    CHECK( material.mDoubleSided == true );
    CHECK_FALSE( material.mTransparent );
    CHECK( TryParam( material, "base_color" )->mNumbers[0] == doctest::Approx( 0.5f ).epsilon( 0.001 ) );
    CHECK( TryParam( material, "metallic" )->mNumbers[0] == 0.75f );
    CHECK( TryParam( material, "roughness" )->mNumbers[0] == 1.0f );
    CHECK( TryParam( material, "emissive" )->mNumbers == vector<f32>{ 1.0f, 0.0f, 0.0f } );

    const auto colorMaybe = TryParam( material, "base_color_map" );
    const auto packedMaybe = TryParam( material, "metallic_roughness_map" );
    REQUIRE( colorMaybe );
    REQUIRE( packedMaybe );
    CHECK( colorMaybe->mTexture != packedMaybe->mTexture );
    size_t images = 0;
    for ( const auto& [path, bytes] : project.mFiles )
        if ( path.starts_with( folder ) and path.ends_with( ".png" ) )
        {
            ++images;
            CHECK( bytes == Pixel() );
            const ImportFile imported = project.Import( path );
            CHECK( static_cast<bool>( imported.mSettings.TryFind( "srgb" ) ) ==
                   ( imported.mId == packedMaybe->mTexture ) );
        }
    CHECK( images == 2 );
    CHECK( project.Model( "models/Robot.glb" ).mMeshes[0].mMaterialId ==
           project.Import( folder + "material_1.mat" ).mId );
}

TEST_CASE( "What a model cuts out by its alpha is cut out, and what it blends is transparent" )
{
    const auto taken = []( string_view alpha ) {
        Project project{ { { "models/Robot.glb", PackedGlb( alpha ) } } };
        project.Extract( "models/Robot.glb" );
        return project.Material( "models/robot_materials/material_1.mat" );
    };
    const MaterialAsset leaf = taken( R"("alphaMode": "MASK", "alphaCutoff": 0.2)" );
    CHECK( leaf.mCutout == 0.2f );
    CHECK_FALSE( leaf.mTransparent );
    // glTF's own where the file does not say.
    CHECK( taken( R"("alphaMode": "MASK")" ).mCutout == 0.5f );
    const MaterialAsset glass = taken( R"("alphaMode": "BLEND")" );
    CHECK( glass.mTransparent == true );
    CHECK_FALSE( glass.mCutout );
}

TEST_CASE( "A model that does not read says why, and leaves nothing behind" )
{
    Project project{ { { "broken.glb", "not a model" } } };
    const auto madeMaybe =
        TryExtractMaterials( ProjectFiles::InMemory( project.mFiles ), *AssetPath::TryFrom( "broken.glb" ) );
    REQUIRE_FALSE( madeMaybe );
    CHECK( madeMaybe.error().starts_with( "broken.glb: " ) );
    CHECK( project.mFiles.size() == 1 );
}
#endif
