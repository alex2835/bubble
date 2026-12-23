#pragma once
#include "bubble/render/render_scene.hpp"
#include "bubble/types/containers.hpp"

namespace bubble
{
// One way a light looks at the scene: a layer of the shadow map drawn
// through it, and found again through it by what is lit.
struct ShadowView
{
    // Depth reversed: nearer the light is greater.
    mat4 mViewProjection{ 1.0f };
    // A texel of its layer in the world's meters.
    f32 mTexel = 0;
};

// A directional light's cascades: what the camera sees out to `distance` cut
// into `count` slices, each the longer the farther it is, and a view around
// each - fine near the camera, where a texel shows, coarse far off. A view's
// size does not change as the camera turns or walks, and it moves by whole
// texels, so shadows' edges do not crawl. Everything from `boundsMin` to
// `boundsMax`, wherever it is along the light, may cast into each.
vector<ShadowView> CascadesOf( vec3 direction,
                               const RenderCamera& camera,
                               f32 aspect,
                               f32 distance,
                               vec3 boundsMin,
                               vec3 boundsMax,
                               u32 count,
                               u32 mapSize );
}
