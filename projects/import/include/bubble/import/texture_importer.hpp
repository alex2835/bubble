#pragma once
#include "bubble/import/importer.hpp"

namespace bubble
{
class Jobs;

// Images into textures, kind "texture" (bubble/assets/texture_asset.hpp):
// .png, .jpg, .jpeg, .tga, .bmp decoded to RGBA8, the mip levels made down to
// 1×1, each pixel the mean of the four above it - in linear light for a color
// image -, and all of it compressed to BC7, a quarter of the size on the disk
// and in the GPU's memory. The settings, every one may be left out:
//
//     { "srgb": true,    colors as a person paints them; false for data -
//                        normals, masks - averaged as stored
//       "mips": true,    the levels below the full size
//       "compress": ... } true or false; unset, an image of 128×128 pixels
//                        or more whose sides divide by four is: a small one
//                        gains little and shows it most
//
// An image that will not decode is refused with the decoder's reason. The work
// is shared out on `jobs`, which outlives the importers' use.
vector<Importer> TextureImporters( Jobs& jobs );
}
