#include "bubble/render/gpu/gpu_texture.hpp"
#include "bubble/assets/texture_asset.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"

namespace bubble
{
namespace
{
// How a format's texels lie: in squares `mSide` across, `mBytes` each.
struct Layout
{
    u32 mSide = 1;
    u32 mBytes = 4;
};

Layout LayoutOf( WGPUTextureFormat format )
{
    switch ( format )
    {
        case WGPUTextureFormat_RGBA8Unorm:
        case WGPUTextureFormat_RGBA8UnormSrgb:
        case WGPUTextureFormat_BGRA8Unorm:
        case WGPUTextureFormat_BGRA8UnormSrgb: return Layout{};
        case WGPUTextureFormat_BC7RGBAUnorm:
        case WGPUTextureFormat_BC7RGBAUnormSrgb: return Layout{ .mSide = 4, .mBytes = 16 };
        default: throw logic_error( "GpuTexture::Write knows 4-byte texels and BC7 only" );
    }
}

WGPUTextureFormat FormatFor( const Gpu& gpu, const TextureAsset& texture )
{
    if ( texture.mFormat == TextureFormat::Bc7 and gpu.TakesBc7() )
        return texture.mSrgb ? WGPUTextureFormat_BC7RGBAUnormSrgb : WGPUTextureFormat_BC7RGBAUnorm;
    return texture.mSrgb ? WGPUTextureFormat_RGBA8UnormSrgb : WGPUTextureFormat_RGBA8Unorm;
}

GpuTextureOptions OptionsFor( const Gpu& gpu, const TextureAsset& texture, string_view label )
{
    if ( texture.mMips.empty() )
        throw logic_error( format( "GpuTexture of {}: an image with no levels", label ) );
    const TextureMip& full = texture.mMips.front();
    return GpuTextureOptions{
        .mSize = { static_cast<i32>( full.mWidth ), static_cast<i32>( full.mHeight ) },
        .mMips = static_cast<u32>( texture.mMips.size() ),
        .mFormat = FormatFor( gpu, texture ),
        .mUsage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst,
        .mLabel = label,
    };
}
}

GpuTexture::GpuTexture( const Gpu& gpu, const GpuTextureOptions& options )
    : mSize( options.mSize ),
      mMips( options.mMips ),
      mFormat( options.mFormat )
{
    WGPUTextureDescriptor descriptor = WGPU_TEXTURE_DESCRIPTOR_INIT;
    descriptor.label = ToGpuString( options.mLabel );
    descriptor.usage = options.mUsage;
    const u32 deep = options.mCube ? 6u : options.mSlices > 0 ? options.mSlices : options.mLayers;
    descriptor.size = WGPUExtent3D{ static_cast<u32>( mSize.x ), static_cast<u32>( mSize.y ), deep };
    descriptor.dimension = options.mSlices > 0 ? WGPUTextureDimension_3D : WGPUTextureDimension_2D;
    descriptor.format = mFormat;
    descriptor.mipLevelCount = mMips;
    descriptor.sampleCount = options.mSamples;
    mTexture = GpuTextureHandle( wgpuDeviceCreateTexture( gpu.Device(), &descriptor ) );
    WGPUTextureViewDescriptor view = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    view.dimension = options.mCube         ? WGPUTextureViewDimension_Cube
                     : options.mSlices > 0 ? WGPUTextureViewDimension_3D
                     : options.mLayers > 1 ? WGPUTextureViewDimension_2DArray
                                           : WGPUTextureViewDimension_2D;
    mView = GpuTextureViewHandle( wgpuTextureCreateView( mTexture.Get(), &view ) );
}

GpuTexture::GpuTexture( const Gpu& gpu, const TextureAsset& texture, string_view label )
    : GpuTexture( gpu, OptionsFor( gpu, texture, label ) )
{
    const bool unpack = texture.mFormat == TextureFormat::Bc7 and not gpu.TakesBc7();
    const TextureAsset unpacked = unpack ? ToRgba8( texture ) : TextureAsset{};
    const vector<TextureMip>& mips = unpack ? unpacked.mMips : texture.mMips;
    for ( u32 mip = 0; mip < mMips; ++mip )
        Write( gpu, mip, AsBytes( mips[mip].mPixels ) );
}

GpuTextureViewHandle GpuTexture::MakeLayerView( u32 layer, u32 mip ) const
{
    WGPUTextureViewDescriptor view = WGPU_TEXTURE_VIEW_DESCRIPTOR_INIT;
    view.dimension = WGPUTextureViewDimension_2D;
    view.baseMipLevel = mip;
    view.mipLevelCount = 1;
    view.baseArrayLayer = layer;
    view.arrayLayerCount = 1;
    return GpuTextureViewHandle( wgpuTextureCreateView( mTexture.Get(), &view ) );
}

ivec2 GpuTexture::MipSize( u32 mip ) const
{
    if ( mip >= mMips )
        throw logic_error( format( "GpuTexture::MipSize of level {}: it has {}", mip, mMips ) );
    return ivec2( max( mSize.x >> mip, 1 ), max( mSize.y >> mip, 1 ) );
}

void GpuTexture::Write( const Gpu& gpu, u32 mip, span<const byte> texels ) const
{
    const ivec2 size = MipSize( mip );
    const Layout texelLayout = LayoutOf( mFormat );
    // Whole squares, a small level's padded: WebGPU copies no less.
    const u32 columns = ( static_cast<u32>( size.x ) + texelLayout.mSide - 1 ) / texelLayout.mSide;
    const u32 rows = ( static_cast<u32>( size.y ) + texelLayout.mSide - 1 ) / texelLayout.mSide;
    const u32 rowBytes = columns * texelLayout.mBytes;
    if ( texels.size() != size_t{ rowBytes } * rows )
        throw logic_error( format( "GpuTexture::Write of {} bytes to level {}: it holds {}x{} texels there",
                                   texels.size(), mip, size.x, size.y ) );
    WGPUTexelCopyTextureInfo destination = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    destination.texture = mTexture.Get();
    destination.mipLevel = mip;
    WGPUTexelCopyBufferLayout layout = WGPU_TEXEL_COPY_BUFFER_LAYOUT_INIT;
    layout.bytesPerRow = rowBytes;
    layout.rowsPerImage = rows;
    const WGPUExtent3D extent{ columns * texelLayout.mSide, rows * texelLayout.mSide, 1 };
    wgpuQueueWriteTexture( gpu.Queue(), &destination, texels.data(), texels.size(), &layout, &extent );
}
}
