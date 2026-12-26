#pragma once
#include "bubble/render/render_scene.hpp"
#include "bubble/types/containers.hpp"

namespace bubble
{
// Where a ray met a model: its triangles, as they were drawn.
struct ModelHit
{
    vec3 mPoint{ 0.0f };
    // The triangle's, pointing back along the ray.
    vec3 mNormal{ 0.0f };
    f32 mDistance = 0;
    // A skinned model's joint that moves the place most, by its number in the
    // model; and the place and its normal in the joint's own space: where a
    // bone_attachment on it hangs what is to stay there.
    opt<u32> mJointMaybe;
    vec3 mOnJoint{ 0.0f };
    vec3 mOnJointNormal{ 0.0f };
};

// The first of `model`'s triangles, posed by `skin` - a matrix a joint, or
// none at rest - and placed by `world`, between `from` and `to`: exact where
// a collider is a capsule around a man, past his ear or between his arm and
// his side. Every vertex of it is posed for that: what a shot asks, not a
// step's every body.
opt<ModelHit> TryHitModel( const ModelAsset& model, span<const mat4> skin, const mat4& world, vec3 from, vec3 to );

// The same of an entity's model as the scene was last gathered: what is on
// the screen. None too for an entity with no model, or one that loads yet.
opt<ModelHit> TryHitModel( const RenderScene& scene, Entity entity, vec3 from, vec3 to );
}
