#pragma once
#include "bubble/types/containers.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
class AssetRegistry;

// How a texture's pixels are kept, numbered as files keep it.
enum class TextureFormat : u8
{
    // RGBA, 8 bits each, rows from the top.
    Rgba8 = 0,
    // BC7: squares of 4×4 pixels in 16 bytes each, a quarter of RGBA8, which
    // the GPU reads as they are. Rows of squares from the top; a side that
    // does not divide by four has its last squares padded.
    Bc7 = 1,
};

// Squares of BC7 that cover a side.
constexpr u32 BlocksOver( u32 side )
{
    return ( side + 3 ) / 4;
}
// A level's bytes, by its size.
u64 TextureBytes( TextureFormat format, u32 width, u32 height );

// One level of a texture, in the texture's format.
struct TextureMip
{
    u32 mWidth = 0;
    u32 mHeight = 0;
    vector<u8> mPixels;
};

// An image as the importer made it: every mip level, the full size first,
// down to 1×1 - or the full size alone. A compressed one's full size divides
// by four: WebGPU takes no other.
struct TextureAsset
{
    TextureFormat mFormat = TextureFormat::Rgba8;
    // Colors stored as sRGB, as an image a person paints; false for data -
    // normals, masks - stored as they are.
    bool mSrgb = true;
    vector<TextureMip> mMips;
};

constexpr string_view cTextureKind = "texture";

// The bytes the importer writes and the loader reads: a header - "BTEX",
// version, format, flags, levels - then each level's size and pixels,
// little-endian.
string WriteTextureAsset( const TextureAsset& texture );
// The error says what is wrong: cut short, another version, a level whose
// size does not fit its pixels.
expected<TextureAsset, string> TryReadTextureAsset( string_view bytes );

// The same image as RGBA8, unpacked if it was compressed: for a GPU that does
// not take the blocks, and for reading pixels.
TextureAsset ToRgba8( const TextureAsset& texture );

// Teaches the registry textures: <id>.texture.
void RegisterTextureLoader( AssetRegistry& registry );
}
