#pragma once
#include "bubble/render/render_scene.hpp"
#include "bubble/types/containers.hpp"

namespace bubble
{
// Which lights get to where: what a camera sees cut into cells, for each a
// bit a light, so that a pixel goes over the few lamps near it rather than
// every one of the level. A cell has all that light any of it - more at
// worst, never less -, so the picture is the same as with no grid. lit.wgsl
// finds the cell of a point (lights_from) as CellOf does.
struct LightGrid
{
    // Across the picture, from its top left, and away from the eye.
    static constexpr ivec2 cTiles{ 16, 9 };
    static constexpr u32 cSlices = 24;
    static constexpr u32 cCells = cSlices * static_cast<u32>( cTiles.x * cTiles.y );

    // Each cell's words one after another, the first light the lowest bit of
    // the first; the cells by rows, then by slices.
    vector<u32> mBits;
    // 32 lights in each; none for no lights.
    u32 mWords = 0;
    // The first slice is a meter deep and each next one longer, by equal
    // steps of the distance's logarithm: this many to a doubling. The last
    // ends where the farthest lamp's light does, and has all that is past it.
    f32 mSlicesPerDoubling = 1;

    // `place` is across the picture, 0 to 1 from its top left; `depth` in
    // meters the way the camera looks.
    u32 CellOf( vec2 place, f32 depth ) const;
    bool Has( u32 cell, u32 light ) const;
};

// Made anew in `grid`, which keeps its room from frame to frame.
void MakeLightGrid( LightGrid& grid, span<const RenderLight> lights, const RenderCamera& camera, f32 aspect );
}
