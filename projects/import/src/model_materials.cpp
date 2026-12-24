#include "bubble/import/model_materials.hpp"
#include "bubble/import/import_file.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"

#ifdef BUBBLE_IMPORT_MODELS
#include "bubble/data/png.hpp"
#include "bubble/types/math.hpp"
#include "model_names.hpp"
#include <assimp/GltfMaterial.h>
#include <assimp/IOStream.hpp>
#include <assimp/IOSystem.hpp>
#include <assimp/Importer.hpp>
#include <assimp/material.h>
#include <assimp/scene.h>
#endif

namespace bubble
{
bool HasMaterials( const ProjectFiles& files, const AssetPath& model )
{
    const auto textMaybe = files.TryRead( ImportFileOf( model ) );
    const auto fileMaybe = textMaybe ? TryParseImportFile( *textMaybe ) : unexpected( string() );
    return fileMaybe and fileMaybe->mSettings.TryFind( "materials" );
}

#ifndef BUBBLE_IMPORT_MODELS
expected<ExtractedMaterials, string> TryExtractMaterials( const ProjectFiles&, const AssetPath& model )
{
    return unexpected( format( "{}: models are not read on this platform", model.View() ) );
}
#else
namespace
{
// A file of the project as assimp reads one.
class ProjectStream final : public Assimp::IOStream
{
public:
    explicit ProjectStream( string bytes ) : mBytes( std::move( bytes ) ) {}

    size_t Read( void* buffer, size_t size, size_t count ) override
    {
        const size_t whole = size == 0 ? 0 : min( count, ( mBytes.size() - mAt ) / size );
        ranges::copy( mBytes.begin() + static_cast<ptrdiff_t>( mAt ),
                      mBytes.begin() + static_cast<ptrdiff_t>( mAt + whole * size ), static_cast<char*>( buffer ) );
        mAt += whole * size;
        return whole;
    }
    size_t Write( const void*, size_t, size_t ) override { return 0; }
    aiReturn Seek( size_t offset, aiOrigin origin ) override
    {
        const size_t at = origin == aiOrigin_SET   ? offset
                          : origin == aiOrigin_CUR ? mAt + offset
                                                   : mBytes.size() - min( offset, mBytes.size() );
        if ( at > mBytes.size() )
            return aiReturn_FAILURE;
        mAt = at;
        return aiReturn_SUCCESS;
    }
    size_t Tell() const override { return mAt; }
    size_t FileSize() const override { return mBytes.size(); }
    void Flush() override {}

private:
    string mBytes;
    size_t mAt = 0;
};

// The project's files for assimp: a model's .mtl and buffers beside it.
class ProjectSystem final : public Assimp::IOSystem
{
public:
    explicit ProjectSystem( const ProjectFiles& files ) : mFiles( files ) {}

    bool Exists( const char* file ) const override
    {
        const auto pathMaybe = AssetPath::TryFrom( file );
        return pathMaybe and mFiles.TryRead( *pathMaybe );
    }
    char getOsSeparator() const override { return '/'; }
    // Owned by assimp until it closes it: its interface.
    Assimp::IOStream* Open( const char* file, const char* ) override
    {
        const auto pathMaybe = AssetPath::TryFrom( file );
        auto bytesMaybe = pathMaybe ? mFiles.TryRead( *pathMaybe ) : unexpected( string() );
        return bytesMaybe ? new ProjectStream( std::move( *bytesMaybe ) ) : nullptr;
    }
    void Close( Assimp::IOStream* stream ) override { delete stream; }

private:
    const ProjectFiles& mFiles;
};

string Lower( string_view text )
{
    string lower( text );
    for ( char& c : lower )
        if ( c >= 'A' and c <= 'Z' )
            c = static_cast<char>( c - 'A' + 'a' );
    return lower;
}

// "Body Paint.001" -> "body_paint_001": a file's name of what a file calls
// a thing.
string FileStem( string_view name, string_view otherwise )
{
    string stem;
    for ( const char c : Lower( name ) )
    {
        const bool kept = ( c >= 'a' and c <= 'z' ) or ( c >= '0' and c <= '9' );
        if ( kept )
            stem.push_back( c );
        else if ( not stem.empty() and stem.back() != '_' )
            stem.push_back( '_' );
    }
    while ( stem.ends_with( '_' ) )
        stem.pop_back();
    return stem.empty() ? string( otherwise ) : stem;
}

string_view FileNameOf( string_view path )
{
    const size_t slash = path.find_last_of( "/\\" );
    return slash == string_view::npos ? path : path.substr( slash + 1 );
}

bool IsImage( string_view path )
{
    const string lower = Lower( path );
    return ranges::any_of( array<string_view, 5>{ ".png", ".jpg", ".jpeg", ".tga", ".bmp" },
                           [&]( string_view extension ) { return lower.ends_with( extension ); } );
}

// A color of linear light as it is picked, in sRGB.
f64 Picked( f32 linear )
{
    const f32 x = clamp( linear, 0.0f, 1.0f );
    const f32 picked = x <= 0.0031308f ? x * 12.92f : 1.055f * pow( x, 1.0f / 2.4f ) - 0.055f;
    // Past what a byte tells apart the digits are noise.
    return round( static_cast<f64>( picked ) * 10000.0 ) / 10000.0;
}

f64 Tidy( f32 number )
{
    return round( static_cast<f64>( number ) * 10000.0 ) / 10000.0;
}

Json AssetLink( const AssetId& assetId, const AssetPath& path )
{
    return Json( Json::Object{ Json::Member{ "asset", Json( assetId.ToString() ) },
                               Json::Member{ "path", Json( path.String() ) } } );
}

class Extraction
{
public:
    Extraction( const ProjectFiles& files, const AssetPath& model, const aiScene& scene )
        : mFiles( files ),
          mModel( model ),
          mScene( scene ),
          // glTF's colors are of linear light, the others' as picked.
          mLinear( Lower( model.Extension() ) == ".glb" or Lower( model.Extension() ) == ".gltf" )
    {
    }

    expected<ExtractedMaterials, string> TryRun()
    {
        auto listedMaybe = mFiles.TryList();
        if ( not listedMaybe )
            return unexpected( std::move( listedMaybe.error() ) );
        for ( ListedFile& file : *listedMaybe )
            mListed.push_back( std::move( file.mPath ) );

        auto importMaybe = TryImportOf( mModel );
        if ( not importMaybe )
            return unexpected( std::move( importMaybe.error() ) );
        Json::Array links;
        if ( const auto linksMaybe = importMaybe->mSettings.TryFind( "materials" );
             linksMaybe and linksMaybe->TryAs<Json::Array>() )
            links = *linksMaybe->TryAs<Json::Array>();

        vector<u32> used;
        for ( u32 m = 0; m < mScene.mNumMeshes; ++m )
            if ( const u32 index = mScene.mMeshes[m]->mMaterialIndex; not ranges::contains( used, index ) )
                used.push_back( index );
        ranges::sort( used );
        vector<string> stems;
        for ( const u32 index : used )
        {
            const string name = MaterialNameOf( mScene, index );
            // assimp's own, for a mesh whose file gives it none.
            if ( name == AI_DEFAULT_MATERIAL_NAME )
                continue;
            ++mMade.mCount;
            const string wanted = FileStem( name, "material" );
            string stem = wanted;
            for ( int number = 2; ranges::contains( stems, stem ); ++number )
                stem = format( "{}_{}", wanted, number );
            stems.push_back( stem );
            auto linkMaybe = TryMaterial( *mScene.mMaterials[index], InFolder( stem + ".mat" ) );
            if ( not linkMaybe )
                return unexpected( std::move( linkMaybe.error() ) );
            erase_if( links, [&]( const Json& link ) {
                const auto nameMaybe = link.TryAs<Json::Object>() ? link.TryFind( "name" ) : nullopt;
                return nameMaybe and nameMaybe->TryAs<string>() and *nameMaybe->TryAs<string>() == name;
            } );
            links.push_back( Json( Json::Object{ Json::Member{ "name", Json( name ) },
                                                 Json::Member{ "material", std::move( *linkMaybe ) } } ) );
        }
        SetSetting( *importMaybe, "materials", Json( std::move( links ) ) );
        if ( auto writtenMaybe = TryWriteImport( mModel, *importMaybe ); not writtenMaybe )
            return unexpected( std::move( writtenMaybe.error() ) );
        return std::move( mMade );
    }

private:
    AssetPath InFolder( string_view name ) const
    {
        const string folder = format( "{}_materials", FileStem( mModel.Stem(), "model" ) );
        const string parent = mModel.Parent().String();
        return *AssetPath::TryFrom( format( "{}{}{}/{}", parent, parent.empty() ? "" : "/", folder, name ) );
    }

    // The file's .import; a new one for a file not looked at yet.
    expected<ImportFile, string> TryImportOf( const AssetPath& path ) const
    {
        const auto textMaybe = mFiles.TryRead( ImportFileOf( path ) );
        if ( not textMaybe )
            return ImportFile{ .mId = AssetId::Generate() };
        auto fileMaybe = TryParseImportFile( *textMaybe );
        if ( not fileMaybe )
            return unexpected( format( "{}: {}", ImportFileOf( path ).View(), fileMaybe.error() ) );
        if ( not fileMaybe->mSettings.TryAs<Json::Object>() )
            fileMaybe->mSettings = Json( Json::Object() );
        return fileMaybe;
    }

    expected<void, string> TryWriteImport( const AssetPath& path, const ImportFile& file ) const
    {
        return TryWrite( ImportFileOf( path ), WriteImportFile( file ) );
    }

    expected<void, string> TryWrite( const AssetPath& path, string_view bytes ) const
    {
        if ( auto writtenMaybe = mFiles.TryWrite( path, bytes ); not writtenMaybe )
            return unexpected( format( "{}: {}", path.View(), writtenMaybe.error() ) );
        return {};
    }

    static void SetSetting( ImportFile& file, string_view name, Json value )
    {
        Json::Object& settings = *file.mSettings.TryAs<Json::Object>();
        const auto found = ranges::find( settings, name, &Json::Member::mKey );
        if ( found != settings.end() )
            found->mValue = std::move( value );
        else
            settings.push_back( Json::Member{ string( name ), std::move( value ) } );
    }

    bool Has( const AssetPath& path ) const { return ranges::contains( mListed, path ); }

    // Its .mat, made unless it is there, and the link to it.
    expected<Json, string> TryMaterial( const aiMaterial& source, const AssetPath& path )
    {
        auto importMaybe = TryImportOf( path );
        if ( not importMaybe )
            return unexpected( std::move( importMaybe.error() ) );
        if ( not Has( path ) )
        {
            auto textMaybe = TryDescribe( source, path );
            if ( not textMaybe )
                return unexpected( std::move( textMaybe.error() ) );
            if ( auto writtenMaybe = TryWrite( path, *textMaybe ); not writtenMaybe )
                return unexpected( std::move( writtenMaybe.error() ) );
            if ( auto writtenMaybe = TryWriteImport( path, *importMaybe ); not writtenMaybe )
                return unexpected( std::move( writtenMaybe.error() ) );
            mMade.mWritten.push_back( path );
        }
        return AssetLink( importMaybe->mId, path );
    }

    Json ColorJson( const aiColor4D& color, opt<f32> alphaMaybe ) const
    {
        const auto channel = [&]( f32 value ) {
            return Json( mLinear ? Picked( value ) : Tidy( min( value, 1.0f ) ) );
        };
        Json::Array numbers{ channel( color.r ), channel( color.g ), channel( color.b ) };
        if ( alphaMaybe )
            numbers.push_back( Json( Tidy( *alphaMaybe ) ) );
        return Json( std::move( numbers ) );
    }

    // The .mat's text: the standard material with what the source says.
    expected<string, string> TryDescribe( const aiMaterial& source, const AssetPath& path )
    {
        const string stem( path.Stem() );
        Json::Object params;
        const auto texture = [&]( string_view param, span<const aiTextureType> types,
                                  bool data ) -> expected<bool, string> {
            for ( const aiTextureType type : types )
            {
                aiString file;
                if ( source.GetTexture( type, 0, &file ) != aiReturn_SUCCESS or file.length == 0 )
                    continue;
                auto linkMaybe = TryTexture( file, format( "{}_{}", stem, param ), data );
                if ( not linkMaybe )
                    return unexpected( std::move( linkMaybe.error() ) );
                if ( not *linkMaybe )
                    return false;
                params.push_back( Json::Member{ string( param ), std::move( **linkMaybe ) } );
                return true;
            }
            return false;
        };

        aiColor4D base( 1.0f, 1.0f, 1.0f, 1.0f );
        if ( source.Get( AI_MATKEY_BASE_COLOR, base ) != aiReturn_SUCCESS )
            source.Get( AI_MATKEY_COLOR_DIFFUSE, base );
        f32 opacity = 1.0f;
        source.Get( AI_MATKEY_OPACITY, opacity );
        // Exporters that mean "opaque" write 0 as often as 1.
        if ( opacity <= 0.0f )
            opacity = 1.0f;
        const auto baseMapMaybe =
            texture( "base_color_map", array{ aiTextureType_BASE_COLOR, aiTextureType_DIFFUSE }, false );
        if ( not baseMapMaybe )
            return unexpected( baseMapMaybe.error() );
        // A black under a map says nothing of the map: a file for a shader that
        // does not multiply the two.
        if ( *baseMapMaybe and base.r + base.g + base.b <= 0.0f )
            base = aiColor4D( 1.0f, 1.0f, 1.0f, 1.0f );
        params.insert( params.begin(), Json::Member{ "base_color", ColorJson( base, opacity ) } );

        // One image of both, as glTF has it, is what the standard material reads.
        aiString metalness;
        aiString roughnessFile;
        const bool both =
            source.GetTexture( aiTextureType_METALNESS, 0, &metalness ) == aiReturn_SUCCESS and
            source.GetTexture( aiTextureType_DIFFUSE_ROUGHNESS, 0, &roughnessFile ) == aiReturn_SUCCESS and
            metalness == roughnessFile;
        bool packed = false;
        if ( both )
        {
            const auto packedMaybe = texture( "metallic_roughness_map", array{ aiTextureType_METALNESS }, true );
            if ( not packedMaybe )
                return unexpected( packedMaybe.error() );
            packed = *packedMaybe;
        }
        else if ( metalness.length > 0 or roughnessFile.length > 0 )
            mMade.mNotes.push_back( format( "{}: metalness and roughness in images of their own are left out - the "
                                            "standard material takes one, green the roughness and blue the metalness",
                                            path.View() ) );
        f32 metallic = packed ? 1.0f : 0.0f;
        source.Get( AI_MATKEY_METALLIC_FACTOR, metallic );
        params.push_back( Json::Member{ "metallic", Json( Tidy( metallic ) ) } );
        f32 roughness = packed ? 1.0f : 0.5f;
        if ( source.Get( AI_MATKEY_ROUGHNESS_FACTOR, roughness ) != aiReturn_SUCCESS and not packed )
        {
            // Blinn's exponent, as old formats have it: the square of our
            // roughness is the width of its highlight. With none of a
            // highlight the exponent says nothing.
            f32 shininess = 0.0f;
            aiColor3D specular( 1.0f, 1.0f, 1.0f );
            source.Get( AI_MATKEY_COLOR_SPECULAR, specular );
            if ( specular.IsBlack() )
                roughness = 1.0f;
            else if ( source.Get( AI_MATKEY_SHININESS, shininess ) == aiReturn_SUCCESS and shininess > 0.0f )
                roughness = pow( 2.0f / ( shininess + 2.0f ), 0.25f );
        }
        params.push_back( Json::Member{ "roughness", Json( Tidy( roughness ) ) } );

        if ( const auto normalMaybe =
                 texture( "normal_map", array{ aiTextureType_NORMALS, aiTextureType_NORMAL_CAMERA }, true );
             not normalMaybe )
            return unexpected( normalMaybe.error() );
        if ( const auto occlusionMaybe =
                 texture( "occlusion_map", array{ aiTextureType_AMBIENT_OCCLUSION, aiTextureType_LIGHTMAP }, true );
             not occlusionMaybe )
            return unexpected( occlusionMaybe.error() );

        aiColor4D emissive( 0.0f, 0.0f, 0.0f, 1.0f );
        source.Get( AI_MATKEY_COLOR_EMISSIVE, emissive );
        const bool dark = emissive.r + emissive.g + emissive.b <= 0.0f;
        // Some generators name the color's image here too, with a black
        // color over it: nothing that glows.
        aiString baseFile;
        aiString emissiveFile;
        source.GetTexture( aiTextureType_DIFFUSE, 0, &baseFile );
        source.GetTexture( aiTextureType_EMISSIVE, 0, &emissiveFile );
        const bool repeated = dark and baseFile.length > 0 and baseFile == emissiveFile;
        const auto emissiveMaybe =
            repeated ? expected<bool, string>( false )
                     : texture( "emissive_map", array{ aiTextureType_EMISSION_COLOR, aiTextureType_EMISSIVE }, false );
        if ( not emissiveMaybe )
            return unexpected( emissiveMaybe.error() );
        if ( *emissiveMaybe and dark )
            emissive = aiColor4D( 1.0f, 1.0f, 1.0f, 1.0f );
        if ( emissive.r + emissive.g + emissive.b > 0.0f )
        {
            params.push_back( Json::Member{ "emissive", ColorJson( emissive, nullopt ) } );
            f32 strength = 1.0f;
            if ( source.Get( AI_MATKEY_EMISSIVE_INTENSITY, strength ) == aiReturn_SUCCESS and strength != 1.0f )
                params.push_back( Json::Member{ "emissive_strength", Json( Tidy( strength ) ) } );
        }

        Json::Object file{ Json::Member{ "version", Json( 1.0 ) } };
        i32 twoSided = 0;
        if ( source.Get( AI_MATKEY_TWOSIDED, twoSided ) == aiReturn_SUCCESS and twoSided != 0 )
            file.push_back( Json::Member{ "double_sided", Json( true ) } );
        // glTF says how its alpha is meant; elsewhere less than whole is see-through.
        aiString mode;
        const bool told = source.Get( AI_MATKEY_GLTF_ALPHAMODE, mode ) == aiReturn_SUCCESS;
        const string_view alphaMode( mode.C_Str() );
        if ( told and alphaMode == "MASK" )
        {
            f32 cutoff = 0.5f;
            source.Get( AI_MATKEY_GLTF_ALPHACUTOFF, cutoff );
            file.push_back( Json::Member{ "cutout", Json( Tidy( clamp( cutoff, 0.0f, 1.0f ) ) ) } );
        }
        else if ( told ? alphaMode != "OPAQUE" : opacity < 1.0f )
            file.push_back( Json::Member{ "transparent", Json( true ) } );
        file.push_back( Json::Member{ "params", Json( std::move( params ) ) } );
        return Json( std::move( file ) ).Write();
    }

    // The project's image the file means, by its path from the model or its
    // name anywhere, the nearest to the model first; nothing when there is none.
    opt<AssetPath> TryFound( string_view file ) const
    {
        const string parent = mModel.Parent().String();
        if ( const auto besideMaybe = AssetPath::TryFrom( format( "{}{}{}", parent, parent.empty() ? "" : "/", file ) );
             besideMaybe and Has( *besideMaybe ) and IsImage( besideMaybe->View() ) )
            return *besideMaybe;
        const string name = Lower( FileNameOf( file ) );
        opt<AssetPath> foundMaybe;
        for ( const AssetPath& path : mListed )
        {
            if ( Lower( path.Filename() ) != name or not IsImage( path.View() ) )
                continue;
            if ( parent.empty() or path.View().starts_with( parent + "/" ) )
                return path;
            if ( not foundMaybe )
                foundMaybe = path;
        }
        return foundMaybe;
    }

    // The image as the project's asset, written when it is packed in the
    // model; no link, with a note, when it is nowhere.
    expected<opt<Json>, string> TryTexture( const aiString& file, const string& stem, bool data )
    {
        const string source( file.C_Str() );
        const auto known = mTextures.find( source );
        opt<AssetPath> pathMaybe = known != mTextures.end() ? opt<AssetPath>( known->second ) : nullopt;
        const aiTexture* embedded = pathMaybe ? nullptr : mScene.GetEmbeddedTexture( file.C_Str() );
        // "*0" is a place in the file, not a name.
        if ( not pathMaybe and not source.starts_with( '*' ) )
            pathMaybe = TryFound( source );
        if ( not pathMaybe and embedded != nullptr )
        {
            auto writtenMaybe = TryUnpack( *embedded, stem );
            if ( not writtenMaybe )
                return unexpected( std::move( writtenMaybe.error() ) );
            pathMaybe = std::move( *writtenMaybe );
            if ( not pathMaybe )
                return opt<Json>();
        }
        if ( not pathMaybe )
        {
            mMade.mNotes.push_back( format( "{}: its image {} is not in the project: add it and choose it in the "
                                            "material",
                                            mModel.View(), FileNameOf( source ) ) );
            return opt<Json>();
        }
        mTextures.insert_or_assign( source, *pathMaybe );
        auto importMaybe = TryImportOf( *pathMaybe );
        if ( not importMaybe )
            return unexpected( std::move( importMaybe.error() ) );
        const bool fresh = not mFiles.TryRead( ImportFileOf( *pathMaybe ) );
        const bool marked = data and not importMaybe->mSettings.TryFind( "srgb" );
        if ( marked )
            SetSetting( *importMaybe, "srgb", Json( false ) );
        if ( fresh or marked )
            if ( auto writtenMaybe = TryWriteImport( *pathMaybe, *importMaybe ); not writtenMaybe )
                return unexpected( std::move( writtenMaybe.error() ) );
        return opt<Json>( AssetLink( importMaybe->mId, *pathMaybe ) );
    }

    // An image packed in the model as a file of the project; nothing, with a
    // note, for a format the engine reads none of.
    expected<opt<AssetPath>, string> TryUnpack( const aiTexture& texture, const string& stem )
    {
        string bytes;
        string extension;
        if ( texture.mHeight == 0 )
        {
            // A file as it was: its bytes behind a pointer to texels, assimp's way.
            bytes.assign( reinterpret_cast<const char*>( texture.pcData ), texture.mWidth );
            extension = "." + Lower( texture.achFormatHint );
        }
        else
        {
            vector<u8> pixels;
            for ( size_t at = 0; at < size_t{ texture.mWidth } * texture.mHeight; ++at )
            {
                const aiTexel& texel = texture.pcData[at];
                pixels.insert( pixels.end(), { texel.r, texel.g, texel.b, texel.a } );
            }
            bytes =
                EncodePng( pixels, ivec2( static_cast<i32>( texture.mWidth ), static_cast<i32>( texture.mHeight ) ) );
            extension = ".png";
        }
        if ( not IsImage( extension ) )
        {
            mMade.mNotes.push_back( format( "{}: an image packed in it is a {}, which the engine does not read",
                                            mModel.View(), extension ) );
            return opt<AssetPath>();
        }
        const string_view named = FileNameOf( texture.mFilename.C_Str() );
        const string wanted = FileStem( named.substr( 0, named.rfind( '.' ) ), stem );
        AssetPath path = InFolder( wanted + extension );
        // Two images of one name are two files.
        for ( int number = 2; ranges::any_of( mTextures, [&]( const auto& known ) { return known.second == path; } );
              ++number )
            path = InFolder( format( "{}_{}{}", wanted, number, extension ) );
        if ( Has( path ) )
            return opt<AssetPath>( path );
        if ( auto writtenMaybe = TryWrite( path, bytes ); not writtenMaybe )
            return unexpected( std::move( writtenMaybe.error() ) );
        mListed.push_back( path );
        mMade.mWritten.push_back( path );
        return opt<AssetPath>( path );
    }

    const ProjectFiles& mFiles;
    const AssetPath& mModel;
    const aiScene& mScene;
    bool mLinear;
    vector<AssetPath> mListed;
    // By what the model calls them, so one image is one file.
    hmap<string, AssetPath> mTextures;
    ExtractedMaterials mMade;
};
}

expected<ExtractedMaterials, string> TryExtractMaterials( const ProjectFiles& files, const AssetPath& model )
{
    Assimp::Importer importer;
    // The importer's from here on: its interface.
    importer.SetIOHandler( new ProjectSystem( files ) );
    const aiScene* scene = importer.ReadFile( model.String(), 0 );
    if ( scene == nullptr or scene->mRootNode == nullptr )
        return unexpected( format( "{}: {}", model.View(), importer.GetErrorString() ) );
    return Extraction( files, model, *scene ).TryRun();
}
#endif
}
