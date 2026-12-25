// How often a body is posed: each frame near the eye, less often where it is
// small on the screen, and seldom where no eye sees it - its shadow may still
// be seen.
#pragma once
#include "bubble/render/render_scene.hpp"

namespace bubble
{
// Seconds from one pose to the next for a body in a ball in the world, 0 is
// each frame. With no eyes - nothing drew the last frame - each frame too.
f32 PoseInterval( span<const RenderEye> eyes, vec3 center, f32 radius );
}
