#include "bubble/assets/texture_asset.hpp"
#include "bubble/assets/asset_registry.hpp"
#include "bubble/data/binary.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include <bc7decomp.h>
#include <cstring>

namespace bubble
{
namespace
{
constexpr string_view cMagic = "BTEX";
constexpr u32 cVersion = 2;
constexpr u32 cSrgbFlag = 1;
}

u64 TextureBytes( TextureFormat format, u32 width, u32 height )
{
    if ( format == TextureFormat::Bc7 )
        return u64{ BlocksOver( width ) } * BlocksOver( height ) * 16;
    return u64{ width } * height * 4;
}

string WriteTextureAsset( const TextureAsset& texture )
{
    BinaryWriter out;
    out.Bytes( cMagic );
    out.U32( cVersion );
    out.U32( static_cast<u32>( texture.mFormat ) );
    out.U32( texture.mSrgb ? cSrgbFlag : 0 );
    out.U32( static_cast<u32>( texture.mMips.size() ) );
    for ( const TextureMip& mip : texture.mMips )
    {
        out.U32( mip.mWidth );
        out.U32( mip.mHeight );
        out.Bytes( mip.mPixels );
    }
    return out.Take();
}

expected<TextureAsset, string> TryReadTextureAsset( string_view bytes )
{
    BinaryReader reader( bytes );
    const auto cutShort = [] { return unexpected( "a texture cut short"s ); };
    const auto magicMaybe = reader.TryBytes( cMagic.size() );
    if ( not magicMaybe or *magicMaybe != cMagic )
        return unexpected( "not a texture the importer made"s );
    const auto versionMaybe = reader.TryU32();
    if ( not versionMaybe )
        return cutShort();
    if ( *versionMaybe != cVersion )
        return unexpected( format( "a texture of version {}, not {}: import it again", *versionMaybe, cVersion ) );
    const auto formatMaybe = reader.TryU32();
    const auto flagsMaybe = reader.TryU32();
    const auto levelsMaybe = reader.TryU32();
    if ( not formatMaybe or not flagsMaybe or not levelsMaybe )
        return cutShort();
    if ( *formatMaybe > static_cast<u32>( TextureFormat::Bc7 ) )
        return unexpected( format( "a texture in format {}, which is none", *formatMaybe ) );

    TextureAsset texture;
    texture.mFormat = static_cast<TextureFormat>( *formatMaybe );
    texture.mSrgb = ( *flagsMaybe & cSrgbFlag ) != 0;
    for ( u32 level = 0; level < *levelsMaybe; ++level )
    {
        const auto widthMaybe = reader.TryU32();
        const auto heightMaybe = reader.TryU32();
        if ( not widthMaybe or not heightMaybe )
            return cutShort();
        if ( *widthMaybe == 0 or *heightMaybe == 0 )
            return unexpected( format( "level {} of a texture is {}x{}", level, *widthMaybe, *heightMaybe ) );
        const auto pixelsMaybe = reader.TryBytes( TextureBytes( texture.mFormat, *widthMaybe, *heightMaybe ) );
        if ( not pixelsMaybe )
            return cutShort();
        texture.mMips.push_back( TextureMip{ .mWidth = *widthMaybe,
                                             .mHeight = *heightMaybe,
                                             .mPixels = vector<u8>( pixelsMaybe->begin(), pixelsMaybe->end() ) } );
    }
    if ( texture.mMips.empty() )
        return unexpected( "a texture with no levels"s );
    if ( not reader.AtEnd() )
        return unexpected( "a texture with more after its last level"s );
    const TextureMip& full = texture.mMips.front();
    if ( texture.mFormat == TextureFormat::Bc7 and ( full.mWidth % 4 != 0 or full.mHeight % 4 != 0 ) )
        return unexpected(
            format( "a compressed texture of {}x{}: its sides divide by four", full.mWidth, full.mHeight ) );
    return texture;
}

TextureAsset ToRgba8( const TextureAsset& texture )
{
    if ( texture.mFormat == TextureFormat::Rgba8 )
        return texture;
    TextureAsset unpacked{ .mFormat = TextureFormat::Rgba8, .mSrgb = texture.mSrgb, .mMips = {} };
    for ( const TextureMip& mip : texture.mMips )
    {
        TextureMip pixels{ .mWidth = mip.mWidth, .mHeight = mip.mHeight, .mPixels = {} };
        pixels.mPixels.resize( TextureBytes( TextureFormat::Rgba8, mip.mWidth, mip.mHeight ) );
        for ( u32 blockY = 0; blockY < BlocksOver( mip.mHeight ); ++blockY )
            for ( u32 blockX = 0; blockX < BlocksOver( mip.mWidth ); ++blockX )
            {
                array<bc7decomp::color_rgba, 16> block;
                const size_t at = ( size_t{ blockY } * BlocksOver( mip.mWidth ) + blockX ) * 16;
                bc7decomp::unpack_bc7( &mip.mPixels[at], block.data() );
                // The padding of a level's last squares is no part of it.
                const u32 columns = min( mip.mWidth - blockX * 4, 4u );
                for ( u32 row = 0; row < min( mip.mHeight - blockY * 4, 4u ); ++row )
                    std::memcpy( &pixels.mPixels[( size_t{ blockY * 4 + row } * mip.mWidth + blockX * 4 ) * 4],
                                 &block[size_t{ row } * 4], size_t{ columns } * 4 );
            }
        unpacked.mMips.push_back( std::move( pixels ) );
    }
    return unpacked;
}

void RegisterTextureLoader( AssetRegistry& registry )
{
    registry.RegisterLoader<TextureAsset>(
        cTextureKind, []( string_view bytes, const AssetPath& ) { return TryReadTextureAsset( bytes ); } );
}
}
