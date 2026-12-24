#include "bubble/import/texture_importer.hpp"
#include "bubble/assets/texture_asset.hpp"
#include "bubble/core/jobs.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/data/value_json.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/math.hpp"
#include <bc7enc.h>
#include <stb_image.h>

namespace bubble
{
namespace
{
struct TextureSettings
{
    bool mSrgb = true;
    bool mMips = true;
    // Unset, as the image is.
    opt<bool> mCompressMaybe;
};

// An image with fewer pixels stays as it is unless told.
constexpr u64 cCompressFrom = u64{ 128 } * 128;

expected<TextureSettings, string> TryReadSettings( const Json& json )
{
    const ValueType type = ValueType::RecordOf( { { Name::Declare( "srgb" ), ValueType::Of( ValueKind::Bool ) },
                                                  { Name::Declare( "mips" ), ValueType::Of( ValueKind::Bool ) },
                                                  { Name::Declare( "compress" ), ValueType::Of( ValueKind::Bool ) } } );
    const AssetCatalog none;
    auto valueMaybe = TryValueFromJson( json, type, "settings", none );
    if ( not valueMaybe )
        return unexpected( std::move( valueMaybe.error() ) );
    TextureSettings settings;
    for ( const ValueField& field : *valueMaybe->TryAs<Value::Record>() )
    {
        const bool flag = *field.mValue.TryAs<bool>();
        if ( field.mName == "srgb"_n )
            settings.mSrgb = flag;
        else if ( field.mName == "mips"_n )
            settings.mMips = flag;
        else
            settings.mCompressMaybe = flag;
    }
    return settings;
}

f32 ToLinear( u8 stored )
{
    const f32 v = static_cast<f32>( stored ) / 255.0f;
    return v <= 0.04045f ? v / 12.92f : pow( ( v + 0.055f ) / 1.055f, 2.4f );
}

u8 FromLinear( f32 linear )
{
    const f32 v = clamp( linear, 0.0f, 1.0f );
    const f32 stored = v <= 0.0031308f ? v * 12.92f : 1.055f * pow( v, 1.0f / 2.4f ) - 0.055f;
    return static_cast<u8>( round( stored * 255.0f ) );
}

// The level below `above`: each pixel the mean of the 2×2 over it - at an
// odd edge, the last row or column again. A color image's colors are
// averaged as light, each by its alpha - what lies under the see-through
// parts of a leaf would darken its edge -, alpha and data as stored.
TextureMip Halve( const TextureMip& above, bool srgb, Jobs& jobs )
{
    // What each stored value is as light, worked out once.
    array<f32, 256> light{};
    for ( size_t stored = 0; stored < light.size(); ++stored )
        light[stored] = ToLinear( static_cast<u8>( stored ) );
    TextureMip below{ .mWidth = max( above.mWidth / 2, 1u ), .mHeight = max( above.mHeight / 2, 1u ), .mPixels = {} };
    below.mPixels.resize( size_t{ below.mWidth } * below.mHeight * 4 );
    jobs.ParallelFor( below.mHeight, 16, [&]( u32 begin, u32 end ) {
        for ( u32 y = begin; y < end; ++y )
            for ( u32 x = 0; x < below.mWidth; ++x )
            {
                array<const u8*, 4> over{};
                size_t corner = 0;
                f32 alphas = 0;
                for ( const u32 sy : { 2 * y, min( 2 * y + 1, above.mHeight - 1 ) } )
                    for ( const u32 sx : { 2 * x, min( 2 * x + 1, above.mWidth - 1 ) } )
                    {
                        over[corner] = &above.mPixels[( size_t{ sy } * above.mWidth + sx ) * 4];
                        alphas += static_cast<f32>( over[corner++][3] );
                    }
                for ( u32 channel = 0; channel < 4; ++channel )
                {
                    const bool asLight = srgb and channel < 3;
                    // None of them seen, they count alike.
                    const bool weighed = asLight and alphas > 0.0f;
                    f32 sum = 0;
                    for ( const u8* pixel : over )
                    {
                        const u8 stored = pixel[channel];
                        sum += ( asLight ? light[stored] : static_cast<f32>( stored ) / 255.0f ) *
                               ( weighed ? static_cast<f32>( pixel[3] ) : 1.0f );
                    }
                    const f32 mean = sum / ( weighed ? alphas : 4.0f );
                    below.mPixels[( size_t{ y } * below.mWidth + x ) * 4 + channel] =
                        asLight ? FromLinear( mean ) : static_cast<u8>( round( mean * 255.0f ) );
                }
            }
    } );
    return below;
}

// The level in BC7, a row of squares a job. A side that does not divide by
// four has its last pixels again in the padding.
TextureMip Compress( const TextureMip& mip, bool srgb, Jobs& jobs )
{
    // The encoder's tables, made once a process.
    static const bool cReady = [] {
        bc7enc_compress_block_init();
        return true;
    }();
    (void)cReady;
    bc7enc_compress_block_params params;
    bc7enc_compress_block_params_init( &params );
    // An eye minds green more than blue; a normal's axes are all alike.
    if ( not srgb )
        bc7enc_compress_block_params_init_linear_weights( &params );

    TextureMip packed{ .mWidth = mip.mWidth, .mHeight = mip.mHeight, .mPixels = {} };
    packed.mPixels.resize( TextureBytes( TextureFormat::Bc7, mip.mWidth, mip.mHeight ) );
    const u32 columns = BlocksOver( mip.mWidth );
    jobs.ParallelFor( BlocksOver( mip.mHeight ), 1, [&]( u32 begin, u32 end ) {
        array<u8, 64> block{};
        for ( u32 blockY = begin; blockY < end; ++blockY )
            for ( u32 blockX = 0; blockX < columns; ++blockX )
            {
                for ( u32 pixel = 0; pixel < 16; ++pixel )
                {
                    const u32 x = min( blockX * 4 + pixel % 4, mip.mWidth - 1 );
                    const u32 y = min( blockY * 4 + pixel / 4, mip.mHeight - 1 );
                    copy_n( &mip.mPixels[( size_t{ y } * mip.mWidth + x ) * 4], 4, &block[size_t{ pixel } * 4] );
                }
                bc7enc_compress_block( &packed.mPixels[( size_t{ blockY } * columns + blockX ) * 16], block.data(),
                                       &params );
            }
    } );
    return packed;
}

expected<string, string> TryImportTexture( string_view source,
                                           const Json& settingsJson,
                                           const AssetPath& path,
                                           Jobs& jobs )
{
    BUBBLE_PROFILE_ZONE();
    const auto settingsMaybe = TryReadSettings( settingsJson );
    if ( not settingsMaybe )
        return unexpected( format( "{}: {}", path.View(), settingsMaybe.error() ) );
    if ( source.size() > static_cast<size_t>( numeric_limits<int>::max() ) )
        return unexpected( format( "{}: too big for the image decoder", path.View() ) );

    int width = 0;
    int height = 0;
    int channels = 0;
    // stb's C interface: bytes in, RGBA out, freed by it.
    stbi_uc* pixels = stbi_load_from_memory( reinterpret_cast<const stbi_uc*>( source.data() ),
                                             static_cast<int>( source.size() ), &width, &height, &channels, 4 );
    if ( pixels == nullptr )
        return unexpected( format( "{}: {}", path.View(), stbi_failure_reason() ) );
    TextureMip full{ .mWidth = static_cast<u32>( width ), .mHeight = static_cast<u32>( height ), .mPixels = {} };
    full.mPixels.assign( pixels, pixels + size_t{ full.mWidth } * full.mHeight * 4 );
    stbi_image_free( pixels );

    const bool byFour = full.mWidth % 4 == 0 and full.mHeight % 4 == 0;
    if ( settingsMaybe->mCompressMaybe == true and not byFour )
        return unexpected( format( "{}: {}x{} does not compress: each side must divide by four. Resize it, or leave "
                                   "compress out",
                                   path.View(), full.mWidth, full.mHeight ) );
    const bool compress =
        settingsMaybe->mCompressMaybe.value_or( byFour and u64{ full.mWidth } * full.mHeight >= cCompressFrom );

    TextureAsset texture{ .mFormat = TextureFormat::Rgba8,
                          .mSrgb = settingsMaybe->mSrgb,
                          .mMips = { std::move( full ) } };
    if ( settingsMaybe->mMips )
        while ( texture.mMips.back().mWidth > 1 or texture.mMips.back().mHeight > 1 )
            texture.mMips.push_back( Halve( texture.mMips.back(), texture.mSrgb, jobs ) );
    if ( compress )
    {
        texture.mFormat = TextureFormat::Bc7;
        for ( TextureMip& mip : texture.mMips )
            mip = Compress( mip, texture.mSrgb, jobs );
    }
    return WriteTextureAsset( texture );
}
}

vector<Importer> TextureImporters( Jobs& jobs )
{
    vector<Importer> importers;
    for ( const string_view extension : { ".png", ".jpg", ".jpeg", ".tga", ".bmp" } )
        importers.push_back( Importer{
            .mExtension = string( extension ),
            .mKind = string( cTextureKind ),
            .mVersion = 3,
            .mImport = [&jobs]( string_view source, const Json& settings, const AssetPath& path )
                -> expected<ImportedAsset, string> { return TryImportTexture( source, settings, path, jobs ); },
            .mSettings = { ImportSetting{ .mName = "srgb",
                                          .mType = ValueType::Of( ValueKind::Bool ),
                                          .mDefault = Value( true ),
                                          .mTooltip = "Colours, as a picture has them; off for data - normals, "
                                                      "roughness - read as they are" },
                           ImportSetting{ .mName = "mips",
                                          .mType = ValueType::Of( ValueKind::Bool ),
                                          .mDefault = Value( true ),
                                          .mTooltip = "Smaller copies for what is far away: no shimmer, faster" },
                           ImportSetting{ .mName = "compress",
                                          .mType = ValueType::Of( ValueKind::Bool ),
                                          .mDefault = nullopt,
                                          .mTooltip = "A quarter of the memory, at a slight loss: BC7. Its sides must "
                                                      "divide by four. Unset, an image of 128 x 128 or more is" } } } );
    return importers;
}
}
