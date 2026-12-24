#pragma once
// Where the water of a level is, and the rings on it. The Water component is
// render_scene.hpp's.
#include "bubble/render/render_scene.hpp"

namespace bubble
{
class World;

// One Water where it lies in the world.
struct WaterPlace
{
    Entity mEntity;
    mat4 mFromWorld{ 1.0f };
    vec3 mMiddle{ 0.0f };
    vec3 mUp{ 0.0f, 1.0f, 0.0f };
    vec2 mHalfSize{ 0.0f };

    // The height of its surface over or under a point; none past its edges.
    opt<f32> TryHeight( vec3 point ) const;
};

// Every water of a scene, as their transforms stand now.
vector<WaterPlace> WatersOf( const Scene& scene );

// The surface over a point - the nearest one, of several -, else the nearest
// under it. The ground is not asked: a hollow below a lake's level and within
// its edges has water in it.
struct WaterSurface
{
    Entity mEntity;
    f32 mHeight = 0;
    vec3 mUp{ 0.0f, 1.0f, 0.0f };
};
opt<WaterSurface> TrySurfaceAt( span<const WaterPlace> waters, vec3 point );

// Rings that spread on a world's waters from where something touched them:
// for the eye alone, a world's service, the render module's.
class WaterRings
{
public:
    // No more at once: the faintest gives way.
    static constexpr u32 cMost = 32;

    // Strength 1 is a jump into it, 0.2 a step.
    void Add( vec3 at, f32 strength );
    // Once a frame.
    void Advance( f32 dt, RenderScene& scene );

private:
    vector<RenderWaterRing> mRings;
};
}
