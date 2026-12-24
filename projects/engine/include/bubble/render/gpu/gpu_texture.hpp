#pragma once
#include "bubble/render/gpu/gpu_handle.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/math.hpp"
#include "bubble/types/number.hpp"

namespace bubble
{
class Gpu;
struct TextureAsset;

struct GpuTextureOptions
{
    ivec2 mSize{ 1 };
    u32 mMips = 1;
    WGPUTextureFormat mFormat = WGPUTextureFormat_RGBA8UnormSrgb;
    // What it is for: sampled, drawn into, copied from or to.
    WGPUTextureUsage mUsage = WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
    // Six square faces, seen as a cube map: +X, -X, +Y, -Y, +Z, -Z.
    bool mCube = false;
    // More than one: an array of images alike.
    u32 mLayers = 1;
    // More than none: a volume so many texels deep.
    u32 mSlices = 0;
    // Of a pixel: more than one to draw into and resolve, never sampled as
    // an ordinary texture.
    u32 mSamples = 1;
    string_view mLabel;
};

// A 2D texture on the GPU, a cube map, an array or a volume, and the view of all its levels, which is what
// shaders sample and passes draw into.
class GpuTexture
{
public:
    GpuTexture() = default;
    GpuTexture( const Gpu& gpu, const GpuTextureOptions& options );
    // An imported image with every level it has, for sampling: colors as
    // sRGB, data as it is, as it was imported - compressed too, unless the
    // GPU does not take it: then unpacked. One with no levels is a
    // logic_error - the loader never makes one.
    GpuTexture( const Gpu& gpu, const TextureAsset& texture, string_view label );

    // One level's texels, rows from the top, packed: 4 bytes a texel, or BC7's
    // squares. A texture made with CopyDst; another size, level or
    // format is a logic_error.
    void Write( const Gpu& gpu, u32 mip, span<const byte> texels ) const;

    WGPUTexture Get() const { return mTexture.Get(); }
    WGPUTextureView View() const { return mView.Get(); }
    // One layer - a cube map's face - of one level, to draw into.
    GpuTextureViewHandle MakeLayerView( u32 layer, u32 mip = 0 ) const;
    ivec2 Size() const { return mSize; }
    // A level's size: half the one before, 1 at least. A level it does not
    // have is a logic_error.
    ivec2 MipSize( u32 mip ) const;
    u32 Mips() const { return mMips; }
    WGPUTextureFormat Format() const { return mFormat; }
    explicit operator bool() const { return static_cast<bool>( mTexture ); }

private:
    GpuTextureHandle mTexture;
    GpuTextureViewHandle mView;
    ivec2 mSize{ 0 };
    u32 mMips = 0;
    WGPUTextureFormat mFormat = WGPUTextureFormat_Undefined;
};
}
