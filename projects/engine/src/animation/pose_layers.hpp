// Layers laid on a pose, a joint at a time: the animation module's own.
#pragma once
#include "bubble/animation/animation_graph.hpp"
#include "bubble/assets/model_asset.hpp"
#include "inertialization.hpp"

namespace bubble
{
// How much of each joint a layer takes: its mask's joints and all that hangs
// from them, the nearest one's word; every joint without a mask. A joint of
// the mask the model lacks is added to `missing`.
vector<f32> MaskWeights( const AnimationLayer& layer, const vector<ModelJoint>& joints, vector<string>& missing );

// Lays `over` on `pose`, each joint by its weight times `weight`. A joint
// taken stands as `over` has it in the model's space, whatever the joints
// under it do in `pose`: a swing made on still hips goes where it went over
// running ones.
void LayOver( span<JointPose> pose,
              span<const JointPose> over,
              span<const f32> weights,
              f32 weight,
              const vector<ModelJoint>& joints );

// Adds how far each joint went from `from` to `to`.
void LayOn( span<JointPose> pose,
            span<const JointPose> from,
            span<const JointPose> to,
            span<const f32> weights,
            f32 weight );
}
