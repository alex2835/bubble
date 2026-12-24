// Bones that hang and swing - spring_bones -: each joint's far end a point
// with a speed, pulled to where the pose has it, by gravity and the wind,
// held at the bone's length and out of capsules (as VRM's spring bones, with
// a step's length told apart from the frame's; and each pulling at the one
// before it, as VRM's do not). For the eye alone.
#pragma once
#include "bubble/animation/animation.hpp"
#include "bubble/assets/model_asset.hpp"

namespace bubble
{
// One joint of a chain, after the one it hangs from.
struct SpringJoint
{
    u32 mJoint = 0;
    // Its far end in its own space: the joint that goes on from it, or as far
    // again as it is from its parent.
    vec3 mTip{ 0.0f };
    // The one of the chain whose far end it hangs from; -1 when that is a
    // bone that does not swing, or some other place of one.
    i32 mHeldBy = -1;
};

// The joints named and all under them, in the model's order. The names of
// those there are not are added to `missing`.
vector<SpringJoint> FindSprings( const vector<ModelJoint>& joints,
                                 const vector<string>& bones,
                                 vector<string>& missing );

// A bone of a body as thick as its skin, in its joint's space.
struct BodyCapsule
{
    u32 mJoint = 0;
    vec3 mFrom{ 0.0f };
    vec3 mTo{ 0.0f };
    f32 mRadius = 0;
};
// A model's bones, but for `springs` and those they hang from: a tail is
// always in the pelvis.
vector<BodyCapsule> CapsulesOf( const ModelAsset& model, const vector<SpringJoint>& springs );

struct WorldCapsule
{
    vec3 mFrom{ 0.0f };
    vec3 mTo{ 0.0f };
    f32 mRadius = 0;
};

// The ground under them, as flat as where it was found.
struct SpringFloor
{
    vec3 mPoint{ 0.0f };
    vec3 mNormal{ 0.0f, 1.0f, 0.0f };
};

// What is about them: what the air does, meters and seconds.
struct SpringAir
{
    vec3 mGravity{ 0.0f, -9.81f, 0.0f };
    vec3 mWind{ 0.0f };
    opt<SpringFloor> mFloorMaybe;
};

// Where the far ends are, in the world; none before the first frame.
struct SpringState
{
    vector<vec3> mTips;
    vector<vec3> mSpeeds;
    vec3 mPlace{ 0.0f };
};

// The chain swung on by dt, and laid on `poses`, the model's joints in its
// space as the clips have them.
void SwingBones( const SpringBones& springs,
                 const vector<ModelJoint>& joints,
                 const vector<SpringJoint>& chain,
                 span<const WorldCapsule> capsules,
                 const SpringAir& air,
                 const mat4& world,
                 f32 dt,
                 span<mat4> poses,
                 SpringState& state );
}
