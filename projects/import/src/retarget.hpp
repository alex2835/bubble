// A clip made for one skeleton played by another: joints matched by name -
// their own, or what of a body they are -, each turned from its rest as the
// clip turns its fellow, arms and legs pointing where they point there though
// the one rests in a T and the other in an A, the hips' travel as long as the
// legs are.
#pragma once
#include "bubble/assets/model_asset.hpp"
#include "bubble/types/utility.hpp"
#include <ozz/animation/offline/raw_animation.h>

namespace ozz::animation
{
class Skeleton;
}

namespace bubble
{
// What of a body a joint is, by its name - Mixamo's, Unreal's, Blender's and
// those like them -: "left_upper_leg", "hips", "right_hand_thumb_1". Empty
// for one it does not know.
string BodyPart( string_view joint );

// A skeleton at rest, the way its skin was bound to it: a file's nodes may
// stand in some clip's pose.
vector<mat4> BindPose( const vector<ModelJoint>& joints );

// Which joint of `from` each of `to` plays; nothing for one that has no
// fellow. A spine of another number of joints is matched along its length.
vector<opt<u32>> MatchJoints( const vector<ModelJoint>& to, const vector<ModelJoint>& from );

struct RetargetSide
{
    const ozz::animation::Skeleton& mSkeleton;
    const vector<ModelJoint>& mJoints;
};

// The clip for `to`, thirty keys a second. The error says the two have no
// body in common, and the joints each has.
expected<ozz::animation::offline::RawAnimation, string> TryRetarget( const ozz::animation::offline::RawAnimation& clip,
                                                                     const RetargetSide& from,
                                                                     const RetargetSide& to );
}
