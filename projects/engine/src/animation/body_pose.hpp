// What a pose made of clips cannot know - the ground under each foot, what
// to look at, how the body is thrown about, what struck it -, laid on it each
// frame: the foot_ik, look_at, lean and flinch components. For the eye alone: nothing here
// changes the game, and a snapshot keeps none of it.
#pragma once
#include "bubble/animation/animation.hpp"
#include "bubble/assets/model_asset.hpp"
#include "bubble/types/function.hpp"
#include "bubble/types/opt_ref.hpp"

namespace bubble
{
// The joints they work on, found by name in a model.
struct BodyJoints
{
    struct Leg
    {
        // The foot, and the two joints over it; -1 for one that is not there.
        i32 mFoot = -1;
        i32 mKnee = -1;
        i32 mHip = -1;
        // The first joint of the foot, if any.
        i32 mToe = -1;
        // How high the foot is over the ground as the model stands at rest.
        f32 mHeight = 0;
    };

    array<Leg, 2> mLegs;
    // The head first, then what is under it down to where the legs begin.
    vector<u32> mHead;
    // Where the model looks at rest, across the ground, in its space.
    vec3 mForward{ 0.0f, 0.0f, 1.0f };
};

// The names of those `joints` lacks are added to `missing`.
BodyJoints FindBodyJoints( const vector<ModelJoint>& joints,
                           string_view leftFoot,
                           string_view rightFoot,
                           string_view head,
                           vector<string>& missing );

// A joint turned by blows, swinging back: about an axis, in the model's space.
struct StruckJoint
{
    u32 mJoint = 0;
    vec3 mTurn{ 0.0f };
    vec3 mSpin{ 0.0f };
};

// What of it goes on from frame to frame.
struct BodyState
{
    // In the joints' order.
    vector<StruckJoint> mStruck;
    // The pelvis's way from its place, meters, and its speed.
    vec3 mShift{ 0.0f };
    vec3 mShiftSpeed{ 0.0f };

    // Each foot's ground: how far over the entity's own, and how it lies.
    array<f32, 2> mGround{};
    array<vec3, 2> mNormals{ vec3( 0.0f, 1.0f, 0.0f ), vec3( 0.0f, 1.0f, 0.0f ) };
    f32 mPelvis = 0;
    // 0 in the air, 1 with the feet set.
    f32 mPlanted = 0;
    // Seconds off the ground, and on it.
    f32 mAirborne = 0;
    f32 mStanding = 0;

    f32 mYaw = 0;
    f32 mPitch = 0;
    f32 mLooking = 0;

    vec3 mVelocity{ 0.0f };
    // Across the ground, the tangent of how far it leans.
    vec3 mLean{ 0.0f };

    // Where the entity was the frame before.
    opt<vec3> mPlaceMaybe;
};

// One animator's pose this frame: its joints in the model's space, and the
// model in the world.
struct BodyFrame
{
    const vector<ModelJoint>& mJoints;
    span<mat4> mPoses;
    mat4 mWorld{ 1.0f };
    f32 mDt = 0;
};

// Ground met by a ray straight down.
struct Ground
{
    f32 mHeight = 0;
    vec3 mNormal{ 0.0f, 1.0f, 0.0f };
};
// The ground between two heights over a place, if any.
using FindGround = function<opt<Ground>( vec3 at, f32 top, f32 bottom )>;

// How an entity moves, as a character knows it: nothing for one that is
// none, which is taken to stand.
struct BodyFooting
{
    bool mOnGround = true;
    f32 mRise = 0;
};

// A blow at `point`, both in the world, on the pose of `frame`.
void Strike( const Flinch& flinch, vec3 point, vec3 impulse, const BodyFrame& frame, BodyState& state );
// Lays on the pose what is left of the blows; the pelvis goes with them only
// with `feetMaybe`, whose feet stay.
void GiveWay( const Flinch& flinch, OptRef<const BodyJoints> feetMaybe, BodyFrame& frame, BodyState& state );
// Leans the body about its feet the way it is being hurried: into a start, a
// stop, a turn.
void LeanBody( const Lean& lean, BodyFrame& frame, BodyState& state );
// Sets each foot as high over the ground under it as its clip has it over
// flat ground, laid along it; the pelvis goes down for the lower one.
// `feet` are the feet's joints as the clips had them, before the body leaned.
void PlantFeet( const FootIk& ik,
                const BodyJoints& joints,
                span<const mat4> feet,
                BodyFooting footing,
                const FindGround& findGround,
                BodyFrame& frame,
                BodyState& state );
// A limb - the foot or the hand of `leg`, and the two joints over it -
// brought to `target` in the model's space, the joint at its end turned as it
// was. A straight one bends to `bend`.
void ReachWithLimb( BodyFrame& frame, const BodyJoints::Leg& leg, vec3 target, vec3 bend );
// The same for a limb_ik: `target` is its entity in the model's space.
void ReachForTarget( const LimbIk& ik, i32 joint, const mat4& target, vec3 forward, BodyFrame& frame );
// Turns the head to a point in the world, the neck and the back helping; let
// go of when it is too far round, or there is none.
void LookAtPoint( const LookAt& look,
                  const BodyJoints& joints,
                  opt<vec3> pointMaybe,
                  BodyFrame& frame,
                  BodyState& state );
}
