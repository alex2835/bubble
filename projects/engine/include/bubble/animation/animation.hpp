#pragma once
#include "bubble/assets/asset_id.hpp"
#include "bubble/core/name.hpp"
#include "bubble/scene/entity.hpp"
#include "bubble/scene/entity_path.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/matrix.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"
#include "bubble/world/module.hpp"

namespace bubble
{
class AssetRegistry;

// Plays an animation graph (bubble/animation/animation_graph.hpp) on its
// entity's model: the skeleton and clips imported beside the model, from
// the same source, posed each frame, and the model drawn so. Its
// parameters start at the graph's defaults; scripts set them.
struct Animator
{
    AssetId mGraph;
    // How fast it all plays: 1 as made, 0 standing.
    f32 mSpeed = 1;
    // Posed each frame, however small on the screen: where the game itself
    // goes by its joints.
    bool mEveryFrame = false;
};

// Hangs its entity on a joint of its parent's animated model - a sword in a
// hand: its transform is then from that joint, not from the parent.
struct BoneAttachment
{
    string mBone;
};

// Three that go beside an animator and correct its pose each frame by what
// no clip knows. They are for the eye alone: nothing in the game follows from
// them.

// Sets the feet on the ground under them - a slope, a step, a stone - as the
// clips set them on flat ground, the pelvis going down for the lower one.
// The ground is the physics' bodies; in the air, as the character over the
// animator says, the clips are left alone.
struct FootIk
{
    f32 mWeight = 1;
    // How far over and under the entity's own height ground is looked for.
    f32 mReach = 0.4f;
    // The feet's joints; the knee and the hip are the two over each.
    string mLeft = "LeftFoot";
    string mRight = "RightFoot";
    // The collision layers that are no ground: its own body's, say.
    vector<Name> mIgnores;
};

// Turns the head to another entity, the neck and the back helping, and lets
// it go when it is behind.
struct LookAt
{
    EntityPath mTarget;
    // From the target, in its own space: eyes over its feet, or a point far
    // before a camera - to look where it looks.
    vec3 mOffset{ 0.0f };
    f32 mWeight = 1;
    string mHead = "Head";
    // The share of the turn the neck and the back take.
    f32 mBody = 0.4f;
    // How far it turns, either way.
    f32 mLimit = 1.2f;
    // Seconds it takes to turn, about.
    f32 mTime = 0.15f;
};

// On an entity under an animated one - its child, or its child's, a sword's
// second grip -: pulls one of its joints here, a hand to a ledge or a foot to
// a pedal, the two joints over it bending as an elbow or a knee does. After
// the clips, foot_ik, lean and look_at.
struct LimbIk
{
    // "LeftHand": the end of the limb.
    string mBone;
    f32 mWeight = 1;
    // The joint turned as this entity is, from how it is at rest: a palm down
    // on a ledge in a rig standing palms down.
    bool mTurn = false;
};

// Leans the body the way it is being hurried: forward into a start, back at
// a stop, into a turn - as far as one must to stay on one's feet.
struct Lean
{
    f32 mAmount = 1;
    f32 mLimit = 0.2f;
    // Seconds over which the hurry is felt.
    f32 mTime = 0.15f;
};

// Beside an animator: the body gives where it is struck - flinch:hit - and
// comes back: the joints under the blow up to the back turn by its lever, and
// with a foot_ik the pelvis goes a little too, the feet staying.
struct Flinch
{
    // 1 as a man of 70 kg gives.
    f32 mAmount = 1;
    // Seconds till it is over, about.
    f32 mTime = 0.4f;
    // The most a joint turns.
    f32 mLimit = 0.6f;
};

// On a skinned model, with an animator or without: bones that hang and swing
// after the rest - a cloak, a tail, hair, a strap. From each bone named, all
// under it: pulled back to where the clip, or the model at rest, has them,
// by gravity and by the level's wind, and kept out of the body they hang on
// and of the ground under it.
struct SpringBones
{
    // The first bone of each chain.
    vector<string> mBones;
    // 0 hangs loose, 1 keeps its shape.
    f32 mStiffness = 0.15f;
    // The share of its swing the air takes: 0 swings on and on, 1 none.
    f32 mDamping = 0.25f;
    f32 mGravity = 1;
    f32 mWind = 1;
    // How far a bone bends from the one it hangs from.
    f32 mLimit = 1.2f;
    // Meters its bones keep from the body: half the cloth's thickness.
    f32 mRadius = 0.03f;
    bool mCollides = true;
};

struct AnimationPlaying
{
    string mClip;
    f32 mPhase = 0;
    f32 mDuration = 0;
};

// How fast the state an animator plays moves its entity, as its clips' root
// went in the last step: in the world, metres a second, and turning about
// the up axis, radians a second. Nothing for a state without root motion.
struct AnimationRootMotion
{
    vec3 mVelocity{ 0.0f };
    f32 mTurn = 0;
};

// A world's animators as scripts and tools reach them: a service. An
// entity's animator plays once its graph, its model and the model's skeleton
// and clips are loaded; what is set before then waits for it.
class AnimationWorld
{
public:
    virtual ~AnimationWorld() = default;

    // A number parameter, or a bool one. The error says what is wrong: no
    // animator, no such parameter (and the ones there are), a value of the
    // other kind, a trigger - which TryTrigger sets.
    virtual expected<void, string> TrySet( Entity entity, string_view parameter, f32 value ) = 0;
    virtual expected<void, string> TrySet( Entity entity, string_view parameter, bool value ) = 0;
    virtual expected<void, string> TryTrigger( Entity entity, string_view trigger ) = 0;
    // The state it plays; nothing before its first step.
    virtual opt<string> TryState( Entity entity ) const = 0;
    // The same of a layer of its graph. The error says there is no such
    // layer, and the ones there are.
    virtual expected<opt<string>, string> TryLayerState( Entity entity, string_view layer ) const = 0;
    // The clip it plays now - of a blend, the one with most weight -, how far
    // through it is and its length in seconds; nothing while it plays none.
    virtual opt<AnimationPlaying> TryPlaying( Entity entity ) const = 0;
    // The state it plays put at a share of its clip, 0 to 1, and no events of
    // what lay between: an editor's hand on the clip's time. False before the
    // animator plays.
    virtual bool TrySeek( Entity entity, f32 phase ) = 0;
    // Nothing for an entity with no animator.
    virtual AnimationRootMotion RootMotion( Entity entity ) const = 0;
    // Where a joint is this frame, in the space of the model; nothing before
    // the animator plays, or for a joint its skeleton lacks.
    virtual opt<mat4> TryJoint( Entity entity, string_view joint ) const = 0;
    // How many bodies the last frame posed: those small on the screen or out
    // of sight are posed less often.
    virtual u32 PosedCount() const = 0;
    // A blow at a point in the world, for its flinch: an impulse in N s, a
    // fist's about 40. False with no flinch, or before the animator plays.
    virtual bool TryFlinch( Entity entity, vec3 point, vec3 impulse ) = 0;
};

// "animator", "bone_attachment", "foot_ik", "look_at", "lean", "flinch",
// "limb_ik" and "spring_bones"; AnimationWorld. While a ragdoll has a model,
// its bones are the pose, and what is attached hangs on them; let go, the
// animator eases out of how it lay. The graph's logic -
// clips' time, transitions, events - goes on each fixed step, in
// Phase::Physics; poses are sampled each frame between the last two steps,
// in Phase::Animation - fewer a second for a body small on the screen or out
// of sight, as the last picture had it -, the models' skin poses (SkinPose) and attached
// entities' places (ParentOffset) written for what comes after.
ModuleType AnimationModule( AssetRegistry& assets );
}
