#include "body_pose.hpp"
#include "bubble/animation/animation.hpp"
#include "bubble/animation/animation_graph.hpp"
#include "bubble/assets/asset_registry.hpp"
#include "bubble/assets/model_asset.hpp"
#include "bubble/core/jobs.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/physics/physics.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/scene/component_types.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scripts/script_api.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/variant.hpp"
#include "bubble/world/app.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"
#include "inertialization.hpp"
#include "ozz_assets.hpp"
#include "pose_layers.hpp"
#include "pose_rate.hpp"
#include "spring_bones.hpp"
#include <cstring>
#include <ozz/animation/runtime/blending_job.h>
#include <ozz/animation/runtime/local_to_model_job.h>
#include <ozz/animation/runtime/sampling_job.h>
#include <ozz/animation/runtime/track_sampling_job.h>
#include <ozz/base/maths/soa_transform.h>
#include <ozz/base/span.h>

namespace bubble
{
namespace
{
// A parameter's value as scripts give it.
using AnimationValue = variant<f32, bool>;

using SoaPose = vector<ozz::math::SoaTransform>;

// Float4x4 is four columns of four floats, as mat4 is: the same bytes, SSE
// or not.
static_assert( sizeof( ozz::math::Float4x4 ) == sizeof( mat4 ) );

mat4 ToMat4( const ozz::math::Float4x4& matrix )
{
    mat4 result;
    std::memcpy( &result, &matrix, sizeof( result ) );
    return result;
}

template <typename T>
ozz::span<T> Span( vector<T>& items )
{
    return ozz::span<T>( items.data(), items.size() );
}

template <typename T>
ozz::span<const T> Span( const vector<T>& items )
{
    return ozz::span<const T>( items.data(), items.size() );
}

// ozz keeps four joints in a SoaTransform, a component across the four
// lanes; the easing wants a struct a joint.
void SoaToJoints( const SoaPose& soa, vector<JointPose>& joints )
{
    for ( size_t j = 0; j < joints.size(); ++j )
    {
        const ozz::math::SoaTransform& t = soa[j / 4];
        const size_t lane = j % 4;
        array<array<f32, 4>, 10> lanes{};
        ozz::math::StorePtrU( t.translation.x, lanes[0].data() );
        ozz::math::StorePtrU( t.translation.y, lanes[1].data() );
        ozz::math::StorePtrU( t.translation.z, lanes[2].data() );
        ozz::math::StorePtrU( t.rotation.x, lanes[3].data() );
        ozz::math::StorePtrU( t.rotation.y, lanes[4].data() );
        ozz::math::StorePtrU( t.rotation.z, lanes[5].data() );
        ozz::math::StorePtrU( t.rotation.w, lanes[6].data() );
        ozz::math::StorePtrU( t.scale.x, lanes[7].data() );
        ozz::math::StorePtrU( t.scale.y, lanes[8].data() );
        ozz::math::StorePtrU( t.scale.z, lanes[9].data() );
        joints[j].mTranslation = vec3( lanes[0][lane], lanes[1][lane], lanes[2][lane] );
        joints[j].mRotation = quat( lanes[6][lane], lanes[3][lane], lanes[4][lane], lanes[5][lane] );
        joints[j].mScale = vec3( lanes[7][lane], lanes[8][lane], lanes[9][lane] );
    }
}

void JointsToSoa( const vector<JointPose>& joints, SoaPose& soa )
{
    for ( size_t s = 0; s < soa.size(); ++s )
    {
        // Lanes past the last joint keep the identity, as ozz pads them.
        array<JointPose, 4> lanes{};
        for ( size_t lane = 0; lane < 4; ++lane )
            if ( s * 4 + lane < joints.size() )
                lanes[lane] = joints[s * 4 + lane];
        const auto load = [&]( auto component ) {
            return ozz::math::simd_float4::Load( component( lanes[0] ), component( lanes[1] ), component( lanes[2] ),
                                                 component( lanes[3] ) );
        };
        soa[s].translation = { load( []( const JointPose& p ) { return p.mTranslation.x; } ),
                               load( []( const JointPose& p ) { return p.mTranslation.y; } ),
                               load( []( const JointPose& p ) { return p.mTranslation.z; } ) };
        soa[s].rotation = { load( []( const JointPose& p ) { return p.mRotation.x; } ),
                            load( []( const JointPose& p ) { return p.mRotation.y; } ),
                            load( []( const JointPose& p ) { return p.mRotation.z; } ),
                            load( []( const JointPose& p ) { return p.mRotation.w; } ) };
        soa[s].scale = { load( []( const JointPose& p ) { return p.mScale.x; } ),
                         load( []( const JointPose& p ) { return p.mScale.y; } ),
                         load( []( const JointPose& p ) { return p.mScale.z; } ) };
    }
}

// The clips of one machine's state sampled into one pose: ozz's buffers.
struct ClipSampler
{
    explicit ClipSampler( const ozz::animation::Skeleton& skeleton )
    {
        mLocals.resize( static_cast<size_t>( skeleton.num_soa_joints() ) );
        mJoints.resize( static_cast<size_t>( skeleton.num_joints() ) );
    }

    // As many clips as play at once: two for a blend along one parameter. A
    // context remembers where in its clip it sampled last.
    void Room( const ozz::animation::Skeleton& skeleton, size_t clips )
    {
        while ( mContexts.size() < clips )
        {
            mContexts.push_back( CreateScope<ozz::animation::SamplingJob::Context>( skeleton.num_joints() ) );
            mSampled.emplace_back( static_cast<size_t>( skeleton.num_soa_joints() ) );
        }
    }

    vector<Scope<ozz::animation::SamplingJob::Context>> mContexts;
    vector<SoaPose> mSampled;
    SoaPose mLocals;
    // The pose, a struct a joint.
    vector<JointPose> mJoints;
};

// A layer's: its state's pose, what it is laid by, and the first frames its
// clips are measured from when it is additive.
struct LayerBuffers
{
    explicit LayerBuffers( const ozz::animation::Skeleton& skeleton ) : mSampler( skeleton ), mFirst( skeleton ) {}

    ClipSampler mSampler;
    ClipSampler mFirst;
    vector<f32> mWeights;
    u32 mSeenEntered = 0;
};

// What a frame's pose is made in, and the poses the last frames showed,
// which an eased transition starts from.
struct PoseBuffers
{
    PoseBuffers( const ozz::animation::Skeleton& skeleton, size_t layers ) : mBody( skeleton )
    {
        const auto joints = static_cast<size_t>( skeleton.num_joints() );
        for ( size_t layer = 0; layer < layers; ++layer )
            mLayers.emplace_back( skeleton );
        mLocals.resize( static_cast<size_t>( skeleton.num_soa_joints() ) );
        mOzzModels.resize( joints );
        mModels.resize( joints );
        mJoints.resize( joints );
        mPrevious.resize( joints );
        mBeforePrevious.resize( joints );
    }

    ClipSampler mBody;
    vector<LayerBuffers> mLayers;
    SoaPose mLocals;
    vector<ozz::math::Float4x4> mOzzModels;
    // Each joint in the model's space, as it is shown.
    vector<mat4> mModels;
    // The ball about them all, as they were sampled last.
    vec3 mMiddle{ 0.0f };
    f32 mReach = 0;
    vector<JointPose> mJoints;
    vector<JointPose> mPrevious;
    vector<JointPose> mBeforePrevious;
    u32 mHistory = 0;
    f32 mLastDt = 0;
    Inertializer mInertializer;
    // Out of a ragdoll: eased from how it lay, unless a state just entered
    // eases it.
    bool mLay = false;
    // The graph state's mEntered the pose last saw.
    u32 mSeenEntered = 0;
    bool mSampledOnce = false;
};

struct PendingSet
{
    string mParameter;
    AnimationValue mValue;
    bool mTrigger = false;
};

// The names of a machine's states, and its own: nothing for the graph's.
struct MachineNames
{
    string mName;
    vector<string> mStates;
};

// An animator's runtime: what it plays, and where it is.
struct AnimatorRuntime
{
    AssetRef<AnimationGraph> mGraph;
    AssetId mModelId;
    AssetRef<ModelAsset> mModel;
    AssetRef<SkeletonAsset> mSkeleton;
    AssetRef<ClipsAsset> mClips;
    // The versions of the graph, model, skeleton and clips it was made from:
    // a reload makes it again.
    array<u32, 4> mVersions{};
    bool mReady = false;
    AnimationGraphState mState;
    // The names of the states and parameters of the graph it was made of:
    // a graph made again goes on by them. Empty before the first.
    // The graph's own states first, then each layer's.
    vector<MachineNames> mMachineNames;
    vector<string> mParameterNames;
    // That graph's version: with the same one there is nothing to start.
    opt<u32> mStartedMaybe;
    // Set before the graph came.
    vector<PendingSet> mPending;
    // The graph's own states first, then each layer's: by state, the clip of
    // each of its points - one for a clip -; nothing for one the model lacks.
    vector<vector<vector<opt<u32>>>> mClipOf;
    Scope<PoseBuffers> mPose;
    // What the last step's root motion asked for, in the world.
    AnimationRootMotion mRootMotion;
    // What was logged last, so it is not again and again.
    string mLogged;
    // foot_ik's, look_at's and lean's: the joints they were told, and where
    // they are.
    array<string, 3> mBodyNames;
    opt<BodyJoints> mBodyJointsMaybe;
    BodyState mBody;
    string mBodyLogged;
    // Since its last pose; and since it was last due for one, which differs by
    // where it began: animators of one rate are not posed in one frame.
    f32 mUnposed = 0;
    f32 mClock = 0;
    // Whether this frame posed it, and by how much time.
    bool mPosed = false;
    f32 mPosedDt = 0;
};

// Spring bones' runtime: the chains of its model, and where they swing.
struct SpringRuntime
{
    AssetRef<ModelAsset> mModel;
    u32 mVersion = 0;
    vector<string> mBones;
    vector<SpringJoint> mChain;
    // Its own model's, that its chains keep out of.
    vector<BodyCapsule> mOwn;
    // The animated body's it hangs on.
    AssetId mBodyId;
    u32 mBodyVersion = 0;
    vector<BodyCapsule> mBody;
    SpringState mState;
    // Its joints this frame, with no animator to have them.
    vector<mat4> mPoses;
};

// One animator as a snapshot keeps it.
struct AnimatorKept
{
    Entity mEntity;
    AnimationGraphState mState;
    AnimationRootMotion mRootMotion;
};

class AnimationSnapshot final : public ModuleSnapshot
{
public:
    vector<AnimatorKept> mAnimators;
};

// Where a clip's root went from one phase to another, in the model's space:
// across the ground, and the turn about the up axis in radians; around the
// seam when the phase wrapped.
pair<vec3, f32> RootTravel( const ClipAsset& clip, f32 from, f32 to, bool wrapped )
{
    const auto sample = [&]( f32 ratio ) {
        ozz::math::Float3 position;
        ozz::animation::Float3TrackSamplingJob positionJob;
        positionJob.track = clip.mRootTranslation.get();
        positionJob.ratio = ratio;
        positionJob.result = &position;
        positionJob.Run();
        ozz::math::Quaternion rotation;
        ozz::animation::QuaternionTrackSamplingJob rotationJob;
        rotationJob.track = clip.mRootRotation.get();
        rotationJob.ratio = ratio;
        rotationJob.result = &rotation;
        rotationJob.Run();
        // The track turns about the up axis alone.
        return pair<vec3, f32>( vec3( position.x, position.y, position.z ), 2.0f * atan2( rotation.y, rotation.w ) );
    };
    const auto between = [&]( f32 a, f32 b ) {
        const auto [atA, turnA] = sample( a );
        const auto [atB, turnB] = sample( b );
        // The short way round: past a half turn the angles wrap.
        const f32 turn = turnB - turnA;
        const f32 full = 2.0f * glm::pi<f32>();
        return pair<vec3, f32>( atB - atA, turn - full * round( turn / full ) );
    };
    if ( not wrapped )
        return between( from, to );
    // Forwards past the end, or backwards past the start.
    const auto first = to < from ? between( from, 1.0f ) : between( from, 0.0f );
    const auto second = to < from ? between( 0.0f, to ) : between( 1.0f, to );
    return { first.first + second.first, first.second + second.second };
}

string Names( const AnimationGraph& graph )
{
    string names;
    for ( const AnimationParameter& parameter : graph.mParameters )
        names += ( names.empty() ? "" : ", " ) + parameter.mName;
    return names.empty() ? "none" : names;
}

string DescribeValue( const AnimationValue& value )
{
    if ( const bool* flag = get_if<bool>( &value ) )
        return *flag ? "true" : "false";
    return format( "{}", get<f32>( value ) );
}

// A clock that needs no more to be due: a pose at the next frame.
constexpr f32 cDue = 1e6f;

class Animation final : public Module, public AnimationWorld
{
public:
    Animation( World& world, AssetRegistry& assets ) : mWorld( world ), mAssets( assets )
    {
        world.OnAdded<Animator>( [this]( Entity entity ) { Build( entity ); } );
        world.OnChanged<Animator>( "graph"_n, [this]( Entity entity ) { Build( entity ); } );
        world.OnRemoved<Animator>( [this]( Entity entity ) {
            Scene& scene = mWorld.GetScene();
            scene.Remove<AnimatorRuntime>( entity );
            scene.Remove<SkinPose>( entity );
        } );
        world.OnRemoved<BoneAttachment>( [this]( Entity entity ) {
            mWorld.GetScene().Remove<ParentOffset>( entity );
            mAttachmentLogged.erase( entity );
        } );
        world.OnRemoved<SpringBones>( [this]( Entity entity ) {
            Scene& scene = mWorld.GetScene();
            scene.Remove<SpringRuntime>( entity );
            mAttachmentLogged.erase( entity );
            if ( not scene.Has<AnimatorRuntime>( entity ) )
                scene.Remove<SkinPose>( entity );
        } );
        world.OnRemoved<LimbIk>( [this]( Entity entity ) { mAttachmentLogged.erase( entity ); } );
        world.AddStep( Phase::Physics, [this]( f32 dt ) { Step( dt ); } );
        world.AddStep( Phase::Animation, [this]( f32 dt ) { Pose( dt ); } );
        world.GetServices().Add<AnimationWorld>( *this );
    }

    Ref<const ModuleSnapshot> TrySnapshot() override
    {
        auto snapshot = CreateRef<AnimationSnapshot>();
        Scene& scene = mWorld.GetScene();
        for ( const Entity entity : scene.EntitiesWith<AnimatorRuntime>() )
        {
            const AnimatorRuntime& runtime = scene.Get<AnimatorRuntime>( entity );
            snapshot->mAnimators.push_back(
                AnimatorKept{ .mEntity = entity, .mState = runtime.mState, .mRootMotion = runtime.mRootMotion } );
        }
        return snapshot;
    }

    void Restoring( OptRef<const ModuleSnapshot> snapshotMaybe ) override
    {
        mRestoring.clear();
        if ( snapshotMaybe )
            mRestoring = static_cast<const AnimationSnapshot&>( *snapshotMaybe ).mAnimators;
        // What the animators play stays loaded across: the ones made again
        // find it in memory and play from the first step, as the originals
        // did.
        Scene& scene = mWorld.GetScene();
        for ( const Entity entity : scene.EntitiesWith<AnimatorRuntime>() )
        {
            const AnimatorRuntime& runtime = scene.Get<AnimatorRuntime>( entity );
            mHeld.push_back( Held{ runtime.mGraph, runtime.mModel, runtime.mSkeleton, runtime.mClips } );
        }
    }

    void Restored() override
    {
        Scene& scene = mWorld.GetScene();
        for ( const AnimatorKept& kept : mRestoring )
            if ( const auto runtimeMaybe = scene.TryGet<AnimatorRuntime>( kept.mEntity ) )
            {
                runtimeMaybe->mState = kept.mState;
                runtimeMaybe->mStartedMaybe.reset();
                runtimeMaybe->mRootMotion = kept.mRootMotion;
                runtimeMaybe->mPending.clear();
            }
        mRestoring.clear();
        for ( const Entity entity : scene.EntitiesWith<AnimatorRuntime>() )
            Prepare( entity, scene.Get<AnimatorRuntime>( entity ) );
        mHeld.clear();
    }

    expected<void, string> TrySet( Entity entity, string_view parameter, f32 value ) override
    {
        return TrySetValue( entity, parameter, AnimationValue( value ), false );
    }

    expected<void, string> TrySet( Entity entity, string_view parameter, bool value ) override
    {
        return TrySetValue( entity, parameter, AnimationValue( value ), false );
    }

    expected<void, string> TrySetValue( Entity entity, string_view parameter, AnimationValue value, bool trigger )
    {
        const auto runtimeMaybe = mWorld.GetScene().TryGet<AnimatorRuntime>( entity );
        if ( not runtimeMaybe )
            return unexpected( format( "{} has no animator", Describe( mWorld.GetScene(), entity ) ) );
        AnimatorRuntime& runtime = *runtimeMaybe;
        const auto graphMaybe = runtime.mGraph.TryGet();
        if ( not graphMaybe )
        {
            runtime.mPending.push_back(
                PendingSet{ .mParameter = string( parameter ), .mValue = value, .mTrigger = trigger } );
            return {};
        }
        StartState( runtime, *graphMaybe );
        return TryApply( runtime, *graphMaybe, parameter, value, trigger );
    }

    expected<void, string> TryTrigger( Entity entity, string_view trigger ) override
    {
        return TrySetValue( entity, trigger, AnimationValue( true ), true );
    }

    opt<string> TryState( Entity entity ) const override
    {
        const auto runtimeMaybe = mWorld.GetScene().TryGet<AnimatorRuntime>( entity );
        if ( not runtimeMaybe or runtimeMaybe->mState.mState < 0 )
            return nullopt;
        const auto graphMaybe = runtimeMaybe->mGraph.TryGet();
        if ( not graphMaybe or static_cast<size_t>( runtimeMaybe->mState.mState ) >= graphMaybe->mStates.size() )
            return nullopt;
        return graphMaybe->mStates[static_cast<size_t>( runtimeMaybe->mState.mState )].mName;
    }

    expected<opt<string>, string> TryLayerState( Entity entity, string_view layer ) const override
    {
        const auto runtimeMaybe = mWorld.GetScene().TryGet<AnimatorRuntime>( entity );
        const auto graphMaybe = runtimeMaybe ? runtimeMaybe->mGraph.TryGet() : nullopt;
        if ( not graphMaybe )
            return opt<string>();
        const auto layerMaybe = graphMaybe->TryLayer( layer );
        if ( not layerMaybe )
        {
            string names;
            for ( const AnimationLayer& there : graphMaybe->mLayers )
                names += ( names.empty() ? "" : ", " ) + there.mName;
            return unexpected( format( "no layer {} (layers: {})", layer, names.empty() ? "none" : names ) );
        }
        if ( *layerMaybe >= runtimeMaybe->mState.mLayers.size() )
            return opt<string>();
        const vector<AnimationState>& states = graphMaybe->mLayers[*layerMaybe].mStates;
        const i32 state = runtimeMaybe->mState.mLayers[*layerMaybe].mState;
        if ( state < 0 or static_cast<size_t>( state ) >= states.size() )
            return opt<string>();
        return opt<string>( states[static_cast<size_t>( state )].mName );
    }

    opt<AnimationPlaying> TryPlaying( Entity entity ) const override
    {
        const auto runtimeMaybe = mWorld.GetScene().TryGet<AnimatorRuntime>( entity );
        if ( not runtimeMaybe or not runtimeMaybe->mReady or runtimeMaybe->mState.mState < 0 )
            return nullopt;
        const string_view clip =
            LeadingClip( *runtimeMaybe->mGraph.TryGet(), runtimeMaybe->mState, runtimeMaybe->mState.mParameters );
        const ClipsAsset& clips = *runtimeMaybe->mClips.TryGet();
        const auto foundMaybe = clips.TryFind( clip );
        if ( not foundMaybe )
            return nullopt;
        return AnimationPlaying{ .mClip = string( clip ),
                                 .mPhase = runtimeMaybe->mState.mPhase,
                                 .mDuration = clips.mClips[*foundMaybe].mDuration };
    }

    bool TrySeek( Entity entity, f32 phase ) override
    {
        const auto runtimeMaybe = mWorld.GetScene().TryGet<AnimatorRuntime>( entity );
        if ( not runtimeMaybe or not runtimeMaybe->mReady or runtimeMaybe->mState.mState < 0 )
            return false;
        AnimationMachineState& state = runtimeMaybe->mState;
        state.mPhase = state.mPhaseBefore = clamp( phase, 0.0f, 1.0f );
        state.mPlayedFrom = state.mPlayedTo = state.mPhase;
        state.mWrapped = state.mPlayedWrapped = false;
        // Shown at once, though the game stands.
        runtimeMaybe->mClock = cDue;
        return true;
    }

    AnimationRootMotion RootMotion( Entity entity ) const override
    {
        const auto runtimeMaybe = mWorld.GetScene().TryGet<AnimatorRuntime>( entity );
        return runtimeMaybe ? runtimeMaybe->mRootMotion : AnimationRootMotion{};
    }

    opt<mat4> TryJoint( Entity entity, string_view joint ) const override
    {
        const auto runtimeMaybe = mWorld.GetScene().TryGet<AnimatorRuntime>( entity );
        if ( not runtimeMaybe or not runtimeMaybe->mReady or not runtimeMaybe->mPose or
             not runtimeMaybe->mPose->mSampledOnce )
            return nullopt;
        const auto jointMaybe = TryJointOf( *runtimeMaybe->mSkeleton.TryGet()->mSkeleton, joint );
        if ( not jointMaybe )
            return nullopt;
        return runtimeMaybe->mPose->mModels[*jointMaybe];
    }

    bool TryFlinch( Entity entity, vec3 point, vec3 impulse ) override
    {
        Scene& scene = mWorld.GetScene();
        const auto flinchMaybe = scene.TryGet<Flinch>( entity );
        const auto runtimeMaybe = scene.TryGet<AnimatorRuntime>( entity );
        if ( not flinchMaybe or not runtimeMaybe or not runtimeMaybe->mReady or not runtimeMaybe->mPose or
             not runtimeMaybe->mPose->mSampledOnce )
            return false;
        Strike( *flinchMaybe, point, impulse,
                BodyFrame{ .mJoints = runtimeMaybe->mModel.TryGet()->mJoints,
                           .mPoses = runtimeMaybe->mPose->mModels,
                           .mWorld = ComputeWorldMatrix( scene, entity ),
                           .mDt = 0 },
                runtimeMaybe->mBody );
        return true;
    }

private:
    static opt<u32> TryJointOf( const ozz::animation::Skeleton& skeleton, string_view name )
    {
        const auto names = skeleton.joint_names();
        for ( u32 j = 0; j < names.size(); ++j )
            if ( names[j] == name )
                return j;
        return nullopt;
    }

    // The asset of the entity's model component, read through reflection:
    // the render module's, which this one does not know.
    AssetId ModelOf( Entity entity ) const
    {
        const auto modelTypeMaybe = mWorld.GetApp().GetComponentTypes().TryFind( "model"_n );
        if ( not modelTypeMaybe )
            return {};
        const MetaAny component = modelTypeMaybe->mGet( mWorld.GetScene(), entity );
        if ( not component )
            return {};
        const auto assetMaybe = mWorld.GetApp().GetReflection().TryGet( component, "asset"_n );
        if ( not assetMaybe )
            return {};
        const AssetId* assetId = static_cast<const MetaAny&>( *assetMaybe ).try_cast<const AssetId>();
        return assetId != nullptr ? *assetId : AssetId{};
    }

    void Build( Entity entity )
    {
        Scene& scene = mWorld.GetScene();
        const Animator& animator = scene.Get<Animator>( entity );
        AnimatorRuntime runtime;
        if ( animator.mGraph )
            runtime.mGraph = mAssets.Load<AnimationGraph>( animator.mGraph );
        scene.Add<AnimatorRuntime>( entity, std::move( runtime ) );
        scene.Remove<SkinPose>( entity );
    }

    // Says what keeps an animator from playing, once until it changes.
    void Report( Entity entity, AnimatorRuntime& runtime, string message )
    {
        if ( message == runtime.mLogged )
            return;
        runtime.mLogged = message;
        LogError( "{}: animator: {}", Describe( mWorld.GetScene(), entity ), message );
    }

    // Every parameter at its default, before the first step or for a new
    // graph, and what was set meanwhile laid on.
    // A graph made again - reloaded, edited - goes on from the state it was
    // in by its name, the parameters by theirs; one that no longer has the
    // state starts over from its entry. A state restored from a snapshot,
    // before any graph was made, stays as it is if the graph can hold it.
    void StartState( AnimatorRuntime& runtime, const AnimationGraph& graph )
    {
        const u32 version = runtime.mGraph.Entry().Version();
        if ( runtime.mStartedMaybe == version )
            return;
        runtime.mStartedMaybe = version;
        const auto remember = [&] {
            runtime.mMachineNames.clear();
            const auto name = [&]( const AnimationMachine& machine, const string& called ) {
                MachineNames& names =
                    runtime.mMachineNames.emplace_back( MachineNames{ .mName = called, .mStates = {} } );
                for ( const AnimationState& state : machine.mStates )
                    names.mStates.push_back( state.mName );
            };
            name( graph, "" );
            for ( const AnimationLayer& layer : graph.mLayers )
                name( layer, layer.mName );
            runtime.mParameterNames.clear();
            for ( const AnimationParameter& parameter : graph.mParameters )
                runtime.mParameterNames.push_back( parameter.mName );
        };
        AnimationGraphState& state = runtime.mState;
        if ( runtime.mMachineNames.empty() )
        {
            if ( state.mParameters.size() == graph.mParameters.size() and
                 state.mState < static_cast<i32>( graph.mStates.size() ) and
                 state.mLayers.size() == graph.mLayers.size() and
                 ranges::equal(
                     state.mLayers, graph.mLayers,
                     []( const auto& layer, const auto& made ) {
                         return layer.mState < static_cast<i32>( made.mStates.size() );
                     } ) )
            {
                remember();
                return;
            }
        }
        else
        {
            // The parameters by name, whatever happens to the state.
            vector<f32> parameters = StartAnimationGraph( graph ).mParameters;
            for ( size_t at = 0; at < graph.mParameters.size(); ++at )
                for ( size_t was = 0; was < runtime.mParameterNames.size() and was < state.mParameters.size(); ++was )
                    if ( runtime.mParameterNames[was] == graph.mParameters[at].mName )
                        parameters[at] = state.mParameters[was];
            // A machine whose states were `names`, its states numbered as
            // `machine` has them: false when it lost the one it was in.
            const auto goesOn = []( const AnimationMachine& machine, const vector<string>& names,
                                    AnimationMachineState& at ) {
                const auto renamed = [&]( i32 index ) -> opt<i32> {
                    if ( index < 0 or index >= static_cast<i32>( names.size() ) )
                        return nullopt;
                    const auto foundMaybe = machine.TryState( names[static_cast<size_t>( index )] );
                    return foundMaybe ? opt<i32>( static_cast<i32>( *foundMaybe ) ) : nullopt;
                };
                const auto nowMaybe = renamed( at.mState );
                if ( nowMaybe )
                {
                    at.mState = *nowMaybe;
                    at.mPrevious = renamed( at.mPrevious ).value_or( -1 );
                    at.mPlayed = renamed( at.mPlayed ).value_or( *nowMaybe );
                }
                // Not stepped yet, or its state still there: on from where it
                // is.
                return at.mState < 0 or nowMaybe.has_value();
            };
            AnimationGraphState made = StartAnimationGraph( graph );
            made.mParameters = std::move( parameters );
            if ( goesOn( graph, runtime.mMachineNames.front().mStates, state ) )
                static_cast<AnimationMachineState&>( made ) = state;
            for ( size_t l = 0; l < graph.mLayers.size(); ++l )
                for ( size_t was = 1; was < runtime.mMachineNames.size() and was <= state.mLayers.size(); ++was )
                    if ( runtime.mMachineNames[was].mName == graph.mLayers[l].mName )
                        if ( AnimationMachineState at = state.mLayers[was - 1];
                             goesOn( graph.mLayers[l], runtime.mMachineNames[was].mStates, at ) )
                            made.mLayers[l] = at;
            state = std::move( made );
            SeeEntered( runtime );
            remember();
            return;
        }
        runtime.mState = StartAnimationGraph( graph );
        SeeEntered( runtime );
        remember();
    }

    // The pose takes the states as they are: nothing is eased into them.
    static void SeeEntered( AnimatorRuntime& runtime )
    {
        if ( not runtime.mPose )
            return;
        runtime.mPose->mSeenEntered = runtime.mState.mEntered;
        for ( size_t l = 0; l < runtime.mPose->mLayers.size() and l < runtime.mState.mLayers.size(); ++l )
            runtime.mPose->mLayers[l].mSeenEntered = runtime.mState.mLayers[l].mEntered;
    }

    expected<void, string> TryApply( AnimatorRuntime& runtime,
                                     const AnimationGraph& graph,
                                     string_view name,
                                     AnimationValue value,
                                     bool trigger )
    {
        const auto parameterMaybe = graph.TryParameter( name );
        if ( not parameterMaybe )
            return unexpected( format( "no parameter {} (parameters: {})", name, Names( graph ) ) );
        const AnimationParameterKind kind = graph.mParameters[*parameterMaybe].mKind;
        if ( trigger and kind != AnimationParameterKind::Trigger )
            return unexpected( format( "{} is not a trigger: set it instead", name ) );
        if ( not trigger and kind == AnimationParameterKind::Trigger )
            return unexpected( format( "{} is a trigger: trigger it instead", name ) );
        if ( kind == AnimationParameterKind::Number and not holds_alternative<f32>( value ) )
            return unexpected( format( "{} is a number, not {}", name, DescribeValue( value ) ) );
        if ( kind == AnimationParameterKind::Bool and not holds_alternative<bool>( value ) )
            return unexpected( format( "{} is true or false, not {}", name, DescribeValue( value ) ) );
        runtime.mState.mParameters[*parameterMaybe] =
            holds_alternative<bool>( value ) ? ( get<bool>( value ) ? 1.0f : 0.0f ) : get<f32>( value );
        return {};
    }

    // Whether the animator plays: its graph, its model and the model's
    // skeleton and clips loaded, and what it plays made of them - again
    // when its model changed or any of them was reloaded.
    bool Prepare( Entity entity, AnimatorRuntime& runtime )
    {
        const AssetId modelId = ModelOf( entity );
        if ( modelId != runtime.mModelId )
        {
            runtime.mModelId = modelId;
            runtime.mModel = modelId ? mAssets.Load<ModelAsset>( modelId ) : AssetRef<ModelAsset>();
            runtime.mSkeleton = modelId ? mAssets.Load<SkeletonAsset>( modelId ) : AssetRef<SkeletonAsset>();
            runtime.mClips = modelId ? mAssets.Load<ClipsAsset>( modelId ) : AssetRef<ClipsAsset>();
            runtime.mReady = false;
        }
        if ( not runtime.mGraph )
            return Unready( entity, runtime, "it has no graph" );
        if ( not modelId )
            return Unready( entity, runtime, "its entity has no model to animate" );
        for ( const AssetEntryBase* entry : { &runtime.mGraph.Entry(), &runtime.mModel.Entry(),
                                              &runtime.mSkeleton.Entry(), &runtime.mClips.Entry() } )
        {
            if ( entry->State() == AssetState::Failed )
                return Unready( entity, runtime, entry->Error() );
            if ( entry->State() == AssetState::Loading )
                return Unready( entity, runtime, "" );
        }
        const array<u32, 4> versions{ runtime.mGraph.Entry().Version(), runtime.mModel.Entry().Version(),
                                      runtime.mSkeleton.Entry().Version(), runtime.mClips.Entry().Version() };
        if ( runtime.mReady and versions == runtime.mVersions )
            return true;

        const AnimationGraph& graph = *runtime.mGraph.TryGet();
        const ozz::animation::Skeleton& skeleton = *runtime.mSkeleton.TryGet()->mSkeleton;
        const ClipsAsset& clips = *runtime.mClips.TryGet();
        const ModelAsset& model = *runtime.mModel.TryGet();
        if ( model.mJoints.size() != static_cast<size_t>( skeleton.num_joints() ) )
            return Unready( entity, runtime,
                            format( "{} has {} joints and its skeleton {}: import it again",
                                    runtime.mModel.Entry().Path().View(), model.mJoints.size(),
                                    skeleton.num_joints() ) );
        StartState( runtime, graph );
        for ( const PendingSet& pending : runtime.mPending )
            if ( auto appliedMaybe = TryApply( runtime, graph, pending.mParameter, pending.mValue, pending.mTrigger );
                 not appliedMaybe )
                LogError( "{}: animator: {}", Describe( mWorld.GetScene(), entity ), appliedMaybe.error() );
        runtime.mPending.clear();

        runtime.mClipOf.clear();
        string missing;
        const auto find = [&]( const string& clip ) -> opt<u32> {
            if ( clip.empty() )
                return nullopt;
            const auto foundMaybe = clips.TryFind( clip );
            if ( not foundMaybe and missing.find( clip ) == string::npos )
                missing += ( missing.empty() ? "" : ", " ) + clip;
            return foundMaybe;
        };
        const auto clipsOf = [&]( const AnimationMachine& machine ) {
            vector<vector<opt<u32>>>& states = runtime.mClipOf.emplace_back();
            for ( const AnimationState& state : machine.mStates )
            {
                vector<opt<u32>>& clipOf = states.emplace_back();
                if ( state.mBlend.empty() )
                    clipOf.push_back( find( state.mClip ) );
                for ( const AnimationBlendPoint& point : state.mBlend )
                    clipOf.push_back( find( point.mClip ) );
            }
        };
        clipsOf( graph );
        for ( const AnimationLayer& layer : graph.mLayers )
            clipsOf( layer );

        // The buffers again when the skeleton changed, or the layers'
        // number.
        if ( not runtime.mPose or versions[2] != runtime.mVersions[2] or not runtime.mReady or
             runtime.mPose->mLayers.size() != graph.mLayers.size() )
        {
            runtime.mPose = CreateScope<PoseBuffers>( skeleton, graph.mLayers.size() );
            SeeEntered( runtime );
        }
        vector<string> lacking;
        for ( size_t l = 0; l < graph.mLayers.size(); ++l )
            runtime.mPose->mLayers[l].mWeights = MaskWeights( graph.mLayers[l], model.mJoints, lacking );
        runtime.mBodyJointsMaybe.reset();

        // Played still: a state of a clip the model lacks holds the rest pose,
        // and a layer takes the joints there are.
        if ( not missing.empty() )
            Report( entity, runtime,
                    format( "{} has no clip {} (clips: {})", runtime.mModel.Entry().Path().View(), missing,
                            clips.Names() ) );
        else if ( not lacking.empty() )
            Report( entity, runtime,
                    format( "{} has no joint {} for a layer's mask (joints: {})", runtime.mModel.Entry().Path().View(),
                            lacking.front(), JointNames( model ) ) );
        else
            runtime.mLogged.clear();
        runtime.mVersions = versions;
        runtime.mReady = true;
        return true;
    }

    static string JointNames( const ModelAsset& model )
    {
        string names;
        for ( const ModelJoint& joint : model.mJoints )
            names += ( names.empty() ? "" : ", " ) + joint.mName;
        return names;
    }

    bool Unready( Entity entity, AnimatorRuntime& runtime, string message )
    {
        runtime.mReady = false;
        if ( not message.empty() )
            Report( entity, runtime, std::move( message ) );
        return false;
    }

    // One fixed step of every animator's graph, in the order the animators
    // lie: what it passes heard as on_animation_event.
    void Step( f32 dt )
    {
        BUBBLE_PROFILE_ZONE_NAMED( "Animation: step" );
        Scene& scene = mWorld.GetScene();
        vector<string> events;
        for ( const Entity entity : scene.EntitiesWith<Animator>() )
        {
            const auto runtimeMaybe = scene.TryGet<AnimatorRuntime>( entity );
            if ( not runtimeMaybe or not Prepare( entity, *runtimeMaybe ) )
                continue;
            AnimatorRuntime& runtime = *runtimeMaybe;
            const ClipsAsset& clips = *runtime.mClips.TryGet();
            const AnimationGraph& graph = *runtime.mGraph.TryGet();
            events.clear();
            StepAnimationGraph(
                graph, runtime.mState, dt, scene.Get<Animator>( entity ).mSpeed,
                [&]( string_view clip ) -> opt<f32> {
                    const auto foundMaybe = clips.TryFind( clip );
                    return foundMaybe ? opt<f32>( clips.mClips[*foundMaybe].mDuration ) : nullopt;
                },
                events );
            runtime.mRootMotion = RootMotionOf( entity, runtime, dt );
            for ( string& event : events )
                mWorld.GetEvents().Emit( ScriptCall{ entity, "on_animation_event"_n,
                                                     vector<ScriptArg>{ ScriptArg( std::move( event ) ) } } );
        }
    }

    // How fast the state the last step played moves its entity, in the world:
    // its clips' root travel, as they are blended, over the step. Nothing for
    // a state without root motion.
    AnimationRootMotion RootMotionOf( Entity entity, const AnimatorRuntime& runtime, f32 dt ) const
    {
        const AnimationGraph& graph = *runtime.mGraph.TryGet();
        const AnimationGraphState& state = runtime.mState;
        if ( state.mPlayed < 0 or dt <= 0 )
            return {};
        const auto played = static_cast<size_t>( state.mPlayed );
        const AnimationState& playing = graph.mStates[played];
        if ( not playing.mRootMotion )
            return {};
        vector<AnimationWeight> weights{ AnimationWeight{ 0, 1.0f } };
        if ( not playing.mBlend.empty() )
            weights = BlendWeights( playing, state.mParameters );
        vec3 travel( 0.0f );
        f32 turn = 0;
        const ClipsAsset& clips = *runtime.mClips.TryGet();
        for ( const AnimationWeight& weight : weights )
        {
            const opt<u32> clipMaybe = runtime.mClipOf[0][played][weight.mPoint];
            if ( not clipMaybe or not clips.mClips[*clipMaybe].mRootTranslation )
                continue;
            const auto [moved, turned] =
                RootTravel( clips.mClips[*clipMaybe], state.mPlayedFrom, state.mPlayedTo, state.mPlayedWrapped );
            travel += moved * weight.mWeight;
            turn += turned * weight.mWeight;
        }
        // The model's space turned and scaled as its entity is.
        const mat3 world( ComputeWorldMatrix( mWorld.GetScene(), entity ) );
        return AnimationRootMotion{ .mVelocity = world * travel / dt, .mTurn = turn / dt };
    }

    // Each animator's pose between the last two steps, the skeletons
    // sampled side by side on Jobs' pool; then the skin poses, then what
    // hangs on joints.
    u32 PosedCount() const override { return mPosedCount; }

    // Whether an animator is posed this frame: by the size of its last pose on
    // the screen, the last time the world was drawn.
    bool Due( Entity entity, AnimatorRuntime& runtime, span<const RenderEye> eyes, f32 dt ) const
    {
        const Scene& scene = mWorld.GetScene();
        runtime.mUnposed += dt;
        runtime.mClock += dt;
        const PoseBuffers& pose = *runtime.mPose;
        f32 interval = 0;
        if ( not pose.mSampledOnce )
            // The first, and from here on its own turn.
            runtime.mClock = cDue;
        else if ( not eyes.empty() and not scene.Get<Animator>( entity ).mEveryFrame )
        {
            // About its joints, and the flesh around them.
            constexpr f32 cAround = 1.15f;
            // Where it stood as the eyes saw it.
            const auto stoodMaybe = scene.TryGet<WorldTransform>( entity );
            const mat4 world = stoodMaybe ? stoodMaybe->mMatrix : ComputeWorldMatrix( scene, entity );
            const f32 scale = max( glm::length( vec3( world[0] ) ),
                                   max( glm::length( vec3( world[1] ) ), glm::length( vec3( world[2] ) ) ) );
            interval = PoseInterval( eyes, vec3( world * vec4( pose.mMiddle, 1.0f ) ), pose.mReach * cAround * scale );
        }
        // The frame nearest to when it is due.
        if ( runtime.mClock + dt * 0.5f < interval )
            return false;
        if ( runtime.mClock >= cDue )
            runtime.mClock = static_cast<f32>( static_cast<u32>( entity ) % 8 ) / 8.0f * ( 1.0f / 30.0f );
        else
            runtime.mClock = clamp( runtime.mClock - interval, 0.0f, interval * 0.5f );
        return true;
    }

    static void Measure( PoseBuffers& pose )
    {
        vec3 low( pose.mModels.front()[3] );
        vec3 high = low;
        for ( const mat4& joint : pose.mModels )
        {
            low = glm::min( low, vec3( joint[3] ) );
            high = glm::max( high, vec3( joint[3] ) );
        }
        pose.mMiddle = ( low + high ) * 0.5f;
        pose.mReach = glm::distance( low, high ) * 0.5f;
    }

    void Pose( f32 dt )
    {
        // Nothing swings on or eases while the game stands.
        if ( mWorld.Paused() )
            dt = 0;
        BUBBLE_PROFILE_ZONE_NAMED( "Animation: pose" );
        Scene& scene = mWorld.GetScene();
        mPosing.clear();
        mFallen.clear();
        const auto renderMaybe = mWorld.GetServices().TryGet<RenderScene>();
        const span<const RenderEye> eyes =
            renderMaybe ? span<const RenderEye>( renderMaybe->mSeenFrom ) : span<const RenderEye>();
        for ( const Entity entity : scene.EntitiesWith<Animator>() )
        {
            const auto runtimeMaybe = scene.TryGet<AnimatorRuntime>( entity );
            if ( not runtimeMaybe )
                continue;
            const auto fallenMaybe = scene.TryGet<RagdollPose>( entity );
            const bool fallen = fallenMaybe and fallenMaybe->mActive;
            runtimeMaybe->mPosed = false;
            if ( Prepare( entity, *runtimeMaybe ) )
            {
                PoseBuffers& pose = *runtimeMaybe->mPose;
                // One that fell lies as its bones do, each frame, and rises at
                // once.
                if ( not Due( entity, *runtimeMaybe, eyes, dt ) and not fallenMaybe )
                    continue;
                runtimeMaybe->mPosed = true;
                runtimeMaybe->mPosedDt = runtimeMaybe->mUnposed;
                runtimeMaybe->mUnposed = 0;
                if ( fallen and fallenMaybe->mPoses.size() == pose.mModels.size() )
                {
                    pose.mModels = fallenMaybe->mPoses;
                    pose.mSampledOnce = true;
                    mFallen.push_back( entity );
                    continue;
                }
                if ( fallenMaybe )
                {
                    if ( fallenMaybe->mPoses.size() == pose.mModels.size() )
                        RiseFrom( *fallenMaybe, entity, *runtimeMaybe );
                    scene.Remove<RagdollPose>( entity );
                }
                mPosing.push_back( entity );
            }
            else if ( not fallen )
                scene.Remove<SkinPose>( entity );
        }
        // The scene only read on the pool: each animator writes its own
        // buffers.
        const Scene& reading = scene;
        const f32 alpha = mWorld.Alpha();
        mWorld.GetApp().GetJobs().ParallelFor( static_cast<u32>( mPosing.size() ), 1, [&]( u32 begin, u32 end ) {
            for ( u32 at = begin; at < end; ++at )
            {
                const AnimatorRuntime& runtime = reading.Get<AnimatorRuntime>( mPosing[at] );
                Sample( runtime, *runtime.mPose, alpha, runtime.mPosedDt );
                Measure( *runtime.mPose );
            }
        } );
        for ( const Entity entity : mPosing )
        {
            BUBBLE_PROFILE_ZONE_NAMED( "Animation: body" );
            AnimatorRuntime& runtime = scene.Get<AnimatorRuntime>( entity );
            CorrectBody( entity, runtime, runtime.mPosedDt );
        }
        // What hangs on joints may be what a limb reaches for, and may hang
        // on that limb.
        {
            BUBBLE_PROFILE_ZONE_NAMED( "Animation: attached" );
            Attach();
            if ( ReachForTargets() )
                Attach();
            if ( Swing( dt ) )
                Attach();
        }
        // One that fell too: what hangs on it swings.
        mPosing.insert( mPosing.end(), mFallen.begin(), mFallen.end() );
        mPosedCount = static_cast<u32>( mPosing.size() );
        BUBBLE_PROFILE_ZONE_NAMED( "Animation: skins" );
        for ( const Entity entity : mPosing )
        {
            const AnimatorRuntime& runtime = scene.Get<AnimatorRuntime>( entity );
            const ModelAsset& model = *runtime.mModel.TryGet();
            const auto poseMaybe = scene.TryGet<SkinPose>( entity );
            SkinPose& skin = poseMaybe ? *poseMaybe : scene.Add<SkinPose>( entity );
            // A paused frame is no pose after another.
            if ( runtime.mPosedDt > 0 )
            {
                skin.mBefore.swap( skin.mMatrices );
                skin.mSpan = skin.mBefore.empty() ? 0.0f : runtime.mPosedDt;
            }
            skin.mMatrices.resize( model.mJoints.size() );
            for ( size_t j = 0; j < model.mJoints.size(); ++j )
                skin.mMatrices[j] = runtime.mPose->mModels[j] * model.mJoints[j].mInverseBind;
        }
    }

    // An animator's pose begins again from how its ragdoll lay, where its
    // entity stands now.
    void RiseFrom( const RagdollPose& lay, Entity entity, AnimatorRuntime& runtime )
    {
        runtime.mBody = BodyState{};
        const mat4 world = ComputeWorldMatrix( mWorld.GetScene(), entity );
        if ( abs( glm::determinant( mat3( world ) ) ) < 1e-12f )
            return;
        const mat4 moved = glm::inverse( world ) * lay.mPlace;
        const vector<ModelJoint>& joints = runtime.mModel.TryGet()->mJoints;
        PoseBuffers& pose = *runtime.mPose;
        for ( size_t j = 0; j < joints.size(); ++j )
        {
            const i32 parent = joints[j].mParent;
            mat4 local =
                parent < 0 ? lay.mPoses[j] : glm::inverse( lay.mPoses[static_cast<size_t>( parent )] ) * lay.mPoses[j];
            if ( j == lay.mFirst )
                local = ( parent < 0 ? mat4( 1.0f ) : glm::inverse( lay.mPoses[static_cast<size_t>( parent )] ) ) *
                        moved * lay.mPoses[j];
            JointPose& joint = pose.mPrevious[j];
            joint.mTranslation = vec3( local[3] );
            mat3 axes( local );
            for ( i32 axis = 0; axis < 3; ++axis )
            {
                joint.mScale[axis] = glm::length( axes[axis] );
                axes[axis] /= max( joint.mScale[axis], 1e-8f );
            }
            joint.mRotation = glm::normalize( glm::quat_cast( axes ) );
        }
        // Lying still, as far as the easing goes.
        pose.mHistory = 1;
        pose.mLay = true;
    }

    // The capsules of a model, kept until it changes.
    static vector<WorldCapsule> InWorld( const vector<BodyCapsule>& capsules,
                                         span<const mat4> poses,
                                         const mat4& world )
    {
        vector<WorldCapsule> placed;
        const f32 scale = glm::length( vec3( world[1] ) );
        for ( const BodyCapsule& capsule : capsules )
        {
            const mat4 joint = world * poses[capsule.mJoint];
            placed.push_back( WorldCapsule{ .mFrom = vec3( joint * vec4( capsule.mFrom, 1.0f ) ),
                                            .mTo = vec3( joint * vec4( capsule.mTo, 1.0f ) ),
                                            .mRadius = capsule.mRadius * scale } );
        }
        return placed;
    }

    // The spring bones swung on by dt, each after the body it hangs on; false
    // when there are none.
    bool Swing( f32 dt )
    {
        Scene& scene = mWorld.GetScene();
        vector<pair<u32, Entity>> swinging;
        for ( const Entity entity : scene.EntitiesWith<SpringBones>() )
        {
            u32 depth = 0;
            for ( Entity at = ParentOf( scene, entity ); scene.Alive( at ); at = ParentOf( scene, at ) )
                ++depth;
            swinging.emplace_back( depth, entity );
        }
        ranges::stable_sort( swinging, {}, &pair<u32, Entity>::first );
        for ( const auto& [depth, entity] : swinging )
        {
            SwingOne( entity, dt );
            // One that hangs on another's joints finds them moved.
            if ( swinging.size() > 1 )
                Attach();
        }
        return not swinging.empty();
    }

    // The ground a cloak spreads on when the one who wears it lies: what is
    // under it, but for himself.
    opt<SpringFloor> FloorUnder( Entity entity, vec3 at, PhysicsWorld& physics ) const
    {
        const Scene& scene = mWorld.GetScene();
        Entity wearer = entity;
        while ( ParentOf( scene, wearer ) != Entity::Null and not scene.Has<AnimatorRuntime>( wearer ) )
            wearer = ParentOf( scene, wearer );
        if ( not scene.Has<AnimatorRuntime>( wearer ) )
            wearer = entity;
        // Farther down than a cloak is long; through so many bones at most.
        constexpr f32 cFloorReach = 2.0f;
        constexpr u32 cFloorTries = 20;
        constexpr f32 cIntoBone = 0.04f;
        // One who lies may have his collar a little in the ground.
        constexpr f32 cFloorAbove = 0.3f;
        const f32 bottom = at.y - cFloorReach;
        at.y += cFloorAbove;
        // His own bones and capsule are in the way, one after another.
        for ( u32 tries = 0; tries < cFloorTries and at.y > bottom; ++tries )
        {
            const auto hitMaybe = physics.TryRaycast( at, vec3( at.x, bottom, at.z ) );
            if ( not hitMaybe )
                return nullopt;
            const Entity hit = hitMaybe->mEntity;
            const bool own = hit == wearer or IsAncestor( scene, wearer, hit ) or
                             ( IsAncestor( scene, hit, wearer ) and scene.Has<CharacterController>( hit ) );
            const bool inside = hitMaybe->mDistance < 1e-4f;
            if ( not own )
            {
                if ( not inside )
                    return SpringFloor{ .mPoint = hitMaybe->mPoint, .mNormal = hitMaybe->mNormal };
                // Come into it out of a bone that lies on it: it is there. At
                // once, it is a wall he leans on.
                return tries > 0 ? opt<SpringFloor>( SpringFloor{ .mPoint = at } ) : nullopt;
            }
            at.y = hitMaybe->mPoint.y - cIntoBone;
        }
        return nullopt;
    }

    void SwingOne( Entity entity, f32 dt )
    {
        Scene& scene = mWorld.GetScene();
        const SpringBones& springs = scene.Get<SpringBones>( entity );
        const auto animatorMaybe = scene.TryGet<AnimatorRuntime>( entity );
        if ( animatorMaybe and ( not animatorMaybe->mReady or not animatorMaybe->mPose ) )
            return;
        // They swing when the one who wears them is posed: over what time had
        // gone.
        Entity wearer = entity;
        while ( scene.Alive( wearer ) and not scene.Has<AnimatorRuntime>( wearer ) )
            wearer = ParentOf( scene, wearer );
        if ( const auto wearerMaybe = scene.Alive( wearer ) ? scene.TryGet<AnimatorRuntime>( wearer ) : nullopt;
             wearerMaybe and wearerMaybe->mReady and scene.Has<SpringRuntime>( entity ) )
        {
            if ( not wearerMaybe->mPosed )
                return;
            dt = wearerMaybe->mPosedDt;
        }
        SpringRuntime& runtime = scene.Has<SpringRuntime>( entity ) ? scene.Get<SpringRuntime>( entity )
                                                                    : scene.Add<SpringRuntime>( entity );
        const AssetId modelId = ModelOf( entity );
        if ( not modelId )
            return SayOnce( entity, format( "{}: spring_bones: its entity has no model", Describe( scene, entity ) ) );
        if ( not runtime.mModel or runtime.mModel.Entry().Id() != modelId )
        {
            runtime.mModel = mAssets.Load<ModelAsset>( modelId );
            runtime.mVersion = 0;
            runtime.mChain.clear();
        }
        const auto modelMaybe = runtime.mModel.TryGet();
        if ( not modelMaybe )
            return;
        const ModelAsset& model = *modelMaybe;
        if ( runtime.mVersion != runtime.mModel.Entry().Version() or runtime.mBones != springs.mBones )
        {
            runtime.mVersion = runtime.mModel.Entry().Version();
            runtime.mBones = springs.mBones;
            vector<string> missing;
            runtime.mChain = FindSprings( model.mJoints, springs.mBones, missing );
            runtime.mOwn = CapsulesOf( model, runtime.mChain );
            runtime.mState = SpringState{};
            if ( missing.empty() )
                mAttachmentLogged.erase( entity );
            else
                SayOnce( entity, format( "{}: spring_bones: {} has no joint {} (joints: {})", Describe( scene, entity ),
                                         runtime.mModel.Entry().Path().View(), missing.front(), JointNames( model ) ) );
        }
        if ( runtime.mChain.empty() )
            return;
        const mat4 world = ComputeWorldMatrix( scene, entity );
        if ( abs( glm::determinant( mat3( world ) ) ) < 1e-12f )
            return;
        if ( not animatorMaybe )
        {
            runtime.mPoses.resize( model.mJoints.size() );
            for ( size_t j = 0; j < model.mJoints.size(); ++j )
                runtime.mPoses[j] = model.mJoints[j].mRest;
        }
        const span<mat4> poses =
            animatorMaybe ? span<mat4>( animatorMaybe->mPose->mModels ) : span<mat4>( runtime.mPoses );

        vector<WorldCapsule> capsules;
        if ( springs.mCollides )
        {
            capsules = InWorld( runtime.mOwn, poses, world );
            Entity body = ParentOf( scene, entity );
            while ( scene.Alive( body ) and not scene.Has<AnimatorRuntime>( body ) )
                body = ParentOf( scene, body );
            const auto bodyMaybe = scene.TryGet<AnimatorRuntime>( body );
            if ( bodyMaybe and bodyMaybe->mReady and bodyMaybe->mPose and bodyMaybe->mPose->mSampledOnce )
            {
                const u32 version = bodyMaybe->mModel.Entry().Version();
                if ( runtime.mBodyId != bodyMaybe->mModelId or runtime.mBodyVersion != version )
                {
                    runtime.mBodyId = bodyMaybe->mModelId;
                    runtime.mBodyVersion = version;
                    runtime.mBody = CapsulesOf( *bodyMaybe->mModel.TryGet(), {} );
                }
                const vector<WorldCapsule> under =
                    InWorld( runtime.mBody, bodyMaybe->mPose->mModels, ComputeWorldMatrix( scene, body ) );
                capsules.insert( capsules.end(), under.begin(), under.end() );
            }
        }
        const auto physicsMaybe = mWorld.GetServices().TryGet<PhysicsWorld>();
        const auto renderMaybe = mWorld.GetServices().TryGet<RenderScene>();
        SpringAir air{ .mGravity = physicsMaybe ? physicsMaybe->Gravity() : vec3( 0.0f, -9.81f, 0.0f ),
                       .mWind = renderMaybe and renderMaybe->mWindMaybe
                                    ? WindAt( *renderMaybe->mWindMaybe, vec3( world[3] ) )
                                    : vec3( 0.0f ),
                       .mFloorMaybe = nullopt };
        if ( springs.mCollides and physicsMaybe )
            air.mFloorMaybe = FloorUnder( entity, vec3( world[3] ), *physicsMaybe );
        SwingBones( springs, model.mJoints, runtime.mChain, capsules, air, world, dt, poses, runtime.mState );

        if ( animatorMaybe )
            return;
        SkinPose& skin = scene.Has<SkinPose>( entity ) ? scene.Get<SkinPose>( entity ) : scene.Add<SkinPose>( entity );
        skin.mMatrices.resize( model.mJoints.size() );
        for ( size_t j = 0; j < model.mJoints.size(); ++j )
            skin.mMatrices[j] = poses[j] * model.mJoints[j].mInverseBind;
    }

    // Every limb_ik's joint brought to its entity; false when there is none.
    bool ReachForTargets()
    {
        Scene& scene = mWorld.GetScene();
        bool any = false;
        for ( const Entity entity : scene.EntitiesWith<LimbIk>() )
        {
            const LimbIk& ik = scene.Get<LimbIk>( entity );
            if ( ik.mWeight <= 0 or ik.mBone.empty() )
                continue;
            Entity body = ParentOf( scene, entity );
            while ( scene.Alive( body ) and not scene.Has<AnimatorRuntime>( body ) )
                body = ParentOf( scene, body );
            const auto runtimeMaybe = scene.TryGet<AnimatorRuntime>( body );
            // A fallen one's hands hold nothing.
            // One not posed this frame reaches as it did.
            if ( not runtimeMaybe or not runtimeMaybe->mReady or not runtimeMaybe->mPose or not runtimeMaybe->mPosed or
                 ranges::contains( mFallen, body ) )
                continue;
            const ModelAsset& model = *runtimeMaybe->mModel.TryGet();
            const auto found = ranges::find( model.mJoints, ik.mBone, &ModelJoint::mName );
            if ( found == model.mJoints.end() )
            {
                SayOnce( entity, format( "{}: limb_ik: {} has no joint {} (joints: {})", Describe( scene, entity ),
                                         runtimeMaybe->mModel.Entry().Path().View(), ik.mBone, JointNames( model ) ) );
                continue;
            }
            mAttachmentLogged.erase( entity );
            BodyFrame frame{ .mJoints = model.mJoints,
                             .mPoses = runtimeMaybe->mPose->mModels,
                             .mWorld = ComputeWorldMatrix( scene, body ),
                             .mDt = 0 };
            if ( abs( glm::determinant( mat3( frame.mWorld ) ) ) < 1e-12f )
                continue;
            const mat4 target = glm::inverse( frame.mWorld ) * ComputeWorldMatrix( scene, entity );
            const vec3 forward =
                runtimeMaybe->mBodyJointsMaybe ? runtimeMaybe->mBodyJointsMaybe->mForward : vec3( 0.0f, 0.0f, 1.0f );
            ReachForTarget( ik, static_cast<i32>( found - model.mJoints.begin() ), target, forward, frame );
            any = true;
        }
        return any;
    }

    void SayOnce( Entity entity, string message )
    {
        if ( mAttachmentLogged[entity] == message )
            return;
        LogError( "{}", message );
        mAttachmentLogged[entity] = std::move( message );
    }

    // One machine's state: its clips sampled at the phase between the last
    // two steps - or their first frames - and blended. False when it plays
    // none: then the pose is the rest.
    static bool SampleState( const AnimatorRuntime& runtime,
                             const AnimationMachine& machine,
                             const AnimationMachineState& state,
                             const vector<vector<opt<u32>>>& clipOf,
                             ClipSampler& sampler,
                             opt<f32> alphaMaybe )
    {
        const ozz::animation::Skeleton& skeleton = *runtime.mSkeleton.TryGet()->mSkeleton;
        const ClipsAsset& clips = *runtime.mClips.TryGet();
        // The clips that play, with their weights.
        vector<pair<u32, f32>> playing;
        f32 phase = 0;
        if ( state.mState >= 0 )
        {
            const auto s = static_cast<size_t>( state.mState );
            const AnimationState& current = machine.mStates[s];
            if ( alphaMaybe )
            {
                f32 delta = state.mPhase - state.mPhaseBefore;
                if ( state.mWrapped )
                    delta += delta < 0 ? 1.0f : -1.0f;
                phase = state.mPhaseBefore + delta * *alphaMaybe;
                phase = current.mLoop ? phase - floor( phase ) : clamp( phase, 0.0f, 1.0f );
            }
            if ( current.mBlend.empty() )
            {
                if ( clipOf[s][0] )
                    playing.emplace_back( *clipOf[s][0], 1.0f );
            }
            else
                for ( const AnimationWeight& weight : BlendWeights( current, runtime.mState.mParameters ) )
                    if ( clipOf[s][weight.mPoint] and weight.mWeight > 0 )
                        playing.emplace_back( *clipOf[s][weight.mPoint], weight.mWeight );
        }

        const auto rest = skeleton.joint_rest_poses();
        vector<ozz::animation::BlendingJob::Layer> layers;
        size_t only = 0;
        sampler.Room( skeleton, playing.size() );
        for ( size_t at = 0; at < playing.size(); ++at )
        {
            ozz::animation::SamplingJob sampling;
            sampling.animation = clips.mClips[playing[at].first].mAnimation.get();
            sampling.context = sampler.mContexts[at].get();
            sampling.ratio = phase;
            sampling.output = Span( sampler.mSampled[at] );
            if ( not sampling.Run() )
                continue;
            const SoaPose& made = sampler.mSampled[at];
            ozz::animation::BlendingJob::Layer& layer = layers.emplace_back();
            layer.weight = playing[at].second;
            layer.transform = Span( made );
            only = at;
        }
        if ( layers.size() == 1 )
            sampler.mLocals = sampler.mSampled[only];
        else if ( not layers.empty() )
        {
            ozz::animation::BlendingJob blending;
            blending.layers = ozz::span<const ozz::animation::BlendingJob::Layer>( layers.data(), layers.size() );
            blending.rest_pose = rest;
            blending.output = Span( sampler.mLocals );
            if ( not blending.Run() )
                copy_n( rest.begin(), rest.size(), sampler.mLocals.begin() );
        }
        else
            copy_n( rest.begin(), rest.size(), sampler.mLocals.begin() );
        SoaToJoints( sampler.mLocals, sampler.mJoints );
        return not layers.empty();
    }

    // One animator's pose now: its state's, each layer laid on it, eased out
    // of the state before, and taken into the model's space.
    static void Sample( const AnimatorRuntime& runtime, PoseBuffers& pose, f32 alpha, f32 dt )
    {
        const AnimationGraph& graph = *runtime.mGraph.TryGet();
        const ozz::animation::Skeleton& skeleton = *runtime.mSkeleton.TryGet()->mSkeleton;
        const vector<ModelJoint>& joints = runtime.mModel.TryGet()->mJoints;
        const AnimationGraphState& state = runtime.mState;
        SampleState( runtime, graph, state, runtime.mClipOf[0], pose.mBody, alpha );
        pose.mJoints = pose.mBody.mJoints;
        for ( size_t l = 0; l < graph.mLayers.size(); ++l )
        {
            const AnimationLayer& layer = graph.mLayers[l];
            LayerBuffers& buffers = pose.mLayers[l];
            const f32 weight = LayerWeight( layer, state.mParameters );
            if ( weight <= 0 or
                 not SampleState( runtime, layer, state.mLayers[l], runtime.mClipOf[l + 1], buffers.mSampler, alpha ) )
                continue;
            if ( layer.mAdditive )
            {
                SampleState( runtime, layer, state.mLayers[l], runtime.mClipOf[l + 1], buffers.mFirst, nullopt );
                LayOn( pose.mJoints, buffers.mFirst.mJoints, buffers.mSampler.mJoints, buffers.mWeights, weight );
            }
            else
                LayOver( pose.mJoints, buffers.mSampler.mJoints, buffers.mWeights, weight, joints );
        }

        // Eased from where the pose was when a state changed: all of it for
        // the body's, what a layer takes for the layer's.
        if ( pose.mLay and pose.mSeenEntered == state.mEntered )
        {
            constexpr f32 cRiseEasing = 0.4f;
            pose.mInertializer.Begin( pose.mPrevious, {}, 0, pose.mJoints, cRiseEasing );
        }
        pose.mLay = false;
        const auto ease = [&]( const AnimationMachineState& entered, u32& seen, span<const f32> mask ) {
            if ( seen == entered.mEntered )
                return;
            seen = entered.mEntered;
            if ( pose.mHistory >= 1 )
                pose.mInertializer.Begin( pose.mPrevious,
                                          pose.mHistory >= 2 ? span<const JointPose>( pose.mBeforePrevious )
                                                             : span<const JointPose>(),
                                          pose.mLastDt, pose.mJoints, entered.mEnteredEasing, mask );
        };
        ease( state, pose.mSeenEntered, {} );
        for ( size_t l = 0; l < graph.mLayers.size(); ++l )
            ease( state.mLayers[l], pose.mLayers[l].mSeenEntered, pose.mLayers[l].mWeights );
        pose.mInertializer.Apply( pose.mJoints, dt );
        // The pose shown is where the next easing starts; only a frame that
        // moved on measures its speed - a paused one would read as a pose
        // stopped dead.
        if ( dt > 0 and pose.mHistory >= 1 )
        {
            pose.mBeforePrevious.swap( pose.mPrevious );
            pose.mLastDt = dt;
            pose.mHistory = 2;
        }
        pose.mPrevious = pose.mJoints;
        pose.mHistory = max( pose.mHistory, 1u );
        JointsToSoa( pose.mJoints, pose.mLocals );

        const SoaPose& locals = pose.mLocals;
        ozz::animation::LocalToModelJob toModel;
        toModel.skeleton = &skeleton;
        toModel.input = Span( locals );
        toModel.output = Span( pose.mOzzModels );
        toModel.Run();
        for ( size_t j = 0; j < pose.mModels.size(); ++j )
            pose.mModels[j] = ToMat4( pose.mOzzModels[j] );
        pose.mSampledOnce = true;
    }

    // What an animator's foot_ik, look_at, lean and flinch do to its pose. On the
    // main thread: they ask the physics and the scene.
    void CorrectBody( Entity entity, AnimatorRuntime& runtime, f32 dt )
    {
        Scene& scene = mWorld.GetScene();
        const auto feetMaybe = scene.TryGet<FootIk>( entity );
        const auto lookMaybe = scene.TryGet<LookAt>( entity );
        const auto leanMaybe = scene.TryGet<Lean>( entity );
        const auto flinchMaybe = scene.TryGet<Flinch>( entity );
        const auto physicsMaybe = mWorld.GetServices().TryGet<PhysicsWorld>();
        if ( not feetMaybe and not lookMaybe and not leanMaybe and not flinchMaybe )
        {
            runtime.mBody = BodyState{};
            return;
        }
        const vector<ModelJoint>& modelJoints = runtime.mModel.TryGet()->mJoints;
        array<string, 3> names{ feetMaybe ? feetMaybe->mLeft : string(), feetMaybe ? feetMaybe->mRight : string(),
                                lookMaybe ? lookMaybe->mHead : string() };
        if ( not runtime.mBodyJointsMaybe or names != runtime.mBodyNames )
        {
            vector<string> missing;
            runtime.mBodyJointsMaybe = FindBodyJoints( modelJoints, names[0], names[1], names[2], missing );
            runtime.mBodyNames = std::move( names );
            string message = missing.empty()
                                 ? string()
                                 : format( "{}: {} has no joint {} for its {} (joints: {})", Describe( scene, entity ),
                                           runtime.mModel.Entry().Path().View(), missing.front(),
                                           missing.front() == runtime.mBodyNames[2] ? "look_at" : "foot_ik",
                                           JointNames( *runtime.mModel.TryGet() ) );
            if ( not message.empty() and message != runtime.mBodyLogged )
                LogError( "{}", message );
            runtime.mBodyLogged = std::move( message );
        }
        const BodyJoints& joints = *runtime.mBodyJointsMaybe;
        BodyFrame frame{ .mJoints = modelJoints,
                         .mPoses = runtime.mPose->mModels,
                         .mWorld = ComputeWorldMatrix( scene, entity ),
                         .mDt = dt };
        // An entity made flat has no space to pose in.
        if ( abs( glm::determinant( mat3( frame.mWorld ) ) ) < 1e-12f )
            return;
        if ( feetMaybe )
            mFeet = runtime.mPose->mModels;
        if ( leanMaybe )
            LeanBody( *leanMaybe, frame, runtime.mBody );
        if ( flinchMaybe )
            GiveWay( *flinchMaybe, feetMaybe ? OptRef<const BodyJoints>( joints ) : nullopt, frame, runtime.mBody );
        if ( feetMaybe and physicsMaybe )
        {
            BodyFooting footing;
            for ( Entity at = entity; at != Entity::Null; at = ParentOf( scene, at ) )
                if ( const auto characterMaybe = physicsMaybe->TryCharacter( at ) )
                {
                    footing = { .mOnGround = characterMaybe->mOnGround, .mRise = characterMaybe->mVelocity.y };
                    break;
                }
            const FindGround findGround = [&]( vec3 at, f32 top, f32 bottom ) -> opt<Ground> {
                const auto hitMaybe = physicsMaybe->TryRaycast( vec3( at.x, top, at.z ), vec3( at.x, bottom, at.z ),
                                                                feetMaybe->mIgnores );
                // One that begins in a body has found a wall, not the ground.
                if ( not hitMaybe or hitMaybe->mDistance < 1e-4f )
                    return nullopt;
                return Ground{ .mHeight = hitMaybe->mPoint.y, .mNormal = hitMaybe->mNormal };
            };
            PlantFeet( *feetMaybe, joints, mFeet, footing, findGround, frame, runtime.mBody );
        }
        if ( lookMaybe )
        {
            opt<vec3> pointMaybe;
            if ( not lookMaybe->mTarget.mPath.Empty() )
                if ( const auto targetMaybe = TryResolve( scene, lookMaybe->mTarget, entity ) )
                    pointMaybe = vec3( ComputeWorldMatrix( scene, *targetMaybe ) * vec4( lookMaybe->mOffset, 1.0f ) );
            LookAtPoint( *lookMaybe, joints, pointMaybe, frame, runtime.mBody );
        }
        if ( dt > 0 )
            runtime.mBody.mPlaceMaybe = vec3( frame.mWorld[3] );
    }

    // Each bone_attachment hung on its joint of its parent's pose; one whose
    // parent does not play yet hangs from the parent itself.
    void Attach()
    {
        Scene& scene = mWorld.GetScene();
        for ( const Entity entity : scene.EntitiesWith<BoneAttachment>() )
        {
            const Entity parent = ParentOf( scene, entity );
            const auto runtimeMaybe = scene.TryGet<AnimatorRuntime>( parent );
            if ( not runtimeMaybe or not runtimeMaybe->mReady or not runtimeMaybe->mPose )
            {
                scene.Remove<ParentOffset>( entity );
                continue;
            }
            const string& bone = scene.Get<BoneAttachment>( entity ).mBone;
            const ozz::animation::Skeleton& skeleton = *runtimeMaybe->mSkeleton.TryGet()->mSkeleton;
            const auto jointMaybe = TryJointOf( skeleton, bone );
            if ( not jointMaybe )
            {
                scene.Remove<ParentOffset>( entity );
                SayOnce( entity, format( "{}: bone_attachment: {} has no joint {}", Describe( scene, entity ),
                                         runtimeMaybe->mModel.Entry().Path().View(), bone ) );
                continue;
            }
            mAttachmentLogged.erase( entity );
            const mat4 joint = runtimeMaybe->mPose->mModels[*jointMaybe];
            if ( const auto offsetMaybe = scene.TryGet<ParentOffset>( entity ) )
                offsetMaybe->mMatrix = joint;
            else
                scene.Add<ParentOffset>( entity, joint );
        }
    }

    // An animator's assets, while a world is restored.
    struct Held
    {
        AssetRef<AnimationGraph> mGraph;
        AssetRef<ModelAsset> mModel;
        AssetRef<SkeletonAsset> mSkeleton;
        AssetRef<ClipsAsset> mClips;
    };

    World& mWorld;
    AssetRegistry& mAssets;
    vector<AnimatorKept> mRestoring;
    vector<Held> mHeld;
    // Kept for its room: the animators posed this frame.
    vector<Entity> mPosing;
    // Those a ragdoll has.
    vector<Entity> mFallen;
    u32 mPosedCount = 0;
    // The same: a pose before the body leans.
    vector<mat4> mFeet;
    hmap<Entity, string> mAttachmentLogged;
};

AnimationWorld& AnimationOf( World& world )
{
    return world.Get<AnimationWorld>();
}

void ScriptsOfAnimation( ScriptApi& api )
{
    api.ExtendComponent(
        Name::Declare( "animator" ),
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            type.Method( "layer_state",
                         [&world]( ScriptComponent& self, const string& layer ) {
                             auto stateMaybe = AnimationOf( world ).TryLayerState( self.mEntity, layer );
                             if ( not stateMaybe )
                                 throw LuaError( "animator:layer_state: " + stateMaybe.error() );
                             return *stateMaybe;
                         } )
                .Method( "set",
                         [&world]( ScriptComponent& self, const string& parameter, LuaValue value ) {
                             AnimationWorld& animation = AnimationOf( world );
                             expected<void, string> setMaybe;
                             if ( const auto flagMaybe = value.TryAs<bool>() )
                                 setMaybe = animation.TrySet( self.mEntity, parameter, *flagMaybe );
                             else if ( const auto numberMaybe = value.TryAs<f64>() )
                                 setMaybe =
                                     animation.TrySet( self.mEntity, parameter, static_cast<f32>( *numberMaybe ) );
                             else
                                 throw LuaError( format( "animator:set( \"{}\", ... ): a number or a boolean, not {}",
                                                         parameter, value.Describe() ) );
                             if ( not setMaybe )
                                 throw LuaError( "animator:set: " + setMaybe.error() );
                         } )
                .Method( "trigger",
                         [&world]( ScriptComponent& self, const string& trigger ) {
                             if ( auto setMaybe = AnimationOf( world ).TryTrigger( self.mEntity, trigger );
                                  not setMaybe )
                                 throw LuaError( "animator:trigger: " + setMaybe.error() );
                         } )
                .Property( "state",
                           [&world]( ScriptComponent& self ) { return AnimationOf( world ).TryState( self.mEntity ); } )
                .Property( "root_velocity",
                           [&world]( ScriptComponent& self ) {
                               return AnimationOf( world ).RootMotion( self.mEntity ).mVelocity;
                           } )
                .Property( "root_turn", [&world]( ScriptComponent& self ) {
                    return AnimationOf( world ).RootMotion( self.mEntity ).mTurn;
                } );
        },
        "    function set(self, parameter: string, value: number | boolean): ()\n"
        "    function trigger(self, trigger: string): ()\n"
        "    function layer_state(self, layer: string): string?\n"
        "    state: string?\n"
        "    root_velocity: vector\n"
        "    root_turn: number\n" );
    api.ExtendComponent(
        Name::Declare( "flinch" ),
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            type.Method( "hit", [&world]( ScriptComponent& self, vec3 point, vec3 impulse ) {
                (void)AnimationOf( world ).TryFlinch( self.mEntity, point, impulse );
            } );
        },
        "    function hit(self, point: vector, impulse: vector): ()\n" );
    api.AddCallback( "on_animation_event", "on_animation_event( self, name: string )" );
}
}

ModuleType AnimationModule( AssetRegistry& assets )
{
    return ModuleType{
        .mName = "animation",
        .mDescribe =
            []( Reflection& reflection, ComponentTypes& componentTypes ) {
                reflection.Type<Animator>( "animator" )
                    .Note( "Plays an animation graph (.anim) on the entity's model" )
                    .Field<&Animator::mGraph>( "graph",
                                               { .mTooltip = "The .anim file: its states, clips and transitions",
                                                 .mAssetKind = cAnimationGraphKind.data() } )
                    .Field<&Animator::mSpeed>( "speed", { .mTooltip = "1 as made, 0 stands still" } )
                    .Field<&Animator::mEveryFrame>(
                        "every_frame", { .mTooltip = "Posed each frame, though small on the screen or out of sight: "
                                                     "where the game itself goes by its bones" } );
                reflection.Type<BoneAttachment>( "bone_attachment" )
                    .Note( "Hangs the entity on a bone of its parent's animated model: a sword in a hand" )
                    .Field<&BoneAttachment::mBone>( "bone", { .mTooltip = "The bone's name in the model" } );
                reflection.Type<FootIk>( "foot_ik" )
                    .Note( "Beside an animator: sets the feet on slopes, steps and stones" )
                    .Field<&FootIk::mWeight>( "weight", { .mMin = 0,
                                                          .mMax = 1,
                                                          .mFlags = FieldInfo::Slider,
                                                          .mTooltip = "0 leaves the feet as the clips have them" } )
                    .Field<&FootIk::mReach>(
                        "reach", { .mMin = 0,
                                   .mTooltip = "Meters over and under the entity that ground is looked for: "
                                               "about a character's step_height" } )
                    .Field<&FootIk::mLeft>( "left", { .mTooltip = "The left foot's bone" } )
                    .Field<&FootIk::mRight>( "right", { .mTooltip = "The right foot's bone" } )
                    .Field<&FootIk::mIgnores>( "ignores",
                                               { .mTooltip = "Collision layers that are no ground: its own body's" } );
                reflection.Type<LookAt>( "look_at" )
                    .Note( "Beside an animator: turns the head to another entity, the neck and the back helping" )
                    .Field<&LookAt::mTarget>( "target", { .mTooltip = "What it looks at; empty: nothing" } )
                    .Field<&LookAt::mOffset>(
                        "offset", { .mTooltip = "Meters from the target, in its own space: 0, 1.6, 0 for the "
                                                "eyes of one who stands; 0, 0, -20 of a camera to look "
                                                "where it looks" } )
                    .Field<&LookAt::mWeight>( "weight", { .mMin = 0,
                                                          .mMax = 1,
                                                          .mFlags = FieldInfo::Slider,
                                                          .mTooltip = "0 leaves the head as the clips have it" } )
                    .Field<&LookAt::mHead>( "head", { .mTooltip = "The head's bone" } )
                    .Field<&LookAt::mBody>( "body", { .mMin = 0,
                                                      .mMax = 1,
                                                      .mFlags = FieldInfo::Slider,
                                                      .mTooltip = "The share of the turn the neck and the back take" } )
                    .Field<&LookAt::mLimit>( "limit", { .mMin = 0,
                                                        .mMax = 170,
                                                        .mFlags = FieldInfo::Angle,
                                                        .mTooltip = "How far it turns either way; well past it, it "
                                                                    "gives up" } )
                    .Field<&LookAt::mTime>( "time", { .mMin = 0, .mTooltip = "Seconds a turn takes, about" } );
                reflection.Type<Lean>( "lean" )
                    .Note( "Beside an animator: leans the body into a start, a stop, a turn" )
                    .Field<&Lean::mAmount>(
                        "amount", { .mTooltip = "1 as far as a body must to stay on its feet, 0 not at all" } )
                    .Field<&Lean::mLimit>(
                        "limit",
                        { .mMin = 0, .mMax = 60, .mFlags = FieldInfo::Angle, .mTooltip = "The most it leans" } )
                    .Field<&Lean::mTime>(
                        "time", { .mMin = 0.01f, .mTooltip = "Seconds over which a change of speed is felt" } );
                reflection.Type<LimbIk>( "limb_ik" )
                    .Note( "On an entity under an animated one: pulls a hand or a foot of it here" )
                    .Field<&LimbIk::mBone>( "bone",
                                            { .mTooltip = "The end of the limb, a bone of the model: LeftHand" } )
                    .Field<&LimbIk::mWeight>( "weight", { .mMin = 0,
                                                          .mMax = 1,
                                                          .mFlags = FieldInfo::Slider,
                                                          .mTooltip = "0 leaves the limb as the clips have it" } )
                    .Field<&LimbIk::mTurn>( "turn", { .mTooltip = "The hand turned as this entity is, too, from how it "
                                                                  "is in the model at rest" } );
                reflection.Type<Flinch>( "flinch" )
                    .Note( "Beside an animator: the body gives where a script's flinch:hit strikes it" )
                    .Field<&Flinch::mAmount>( "amount",
                                              { .mMin = 0, .mTooltip = "1 as a man of 70 kg gives, 0 not at all" } )
                    .Field<&Flinch::mTime>( "time", { .mMin = 0.05f, .mTooltip = "Seconds till it is over, about" } )
                    .Field<&Flinch::mLimit>(
                        "limit",
                        { .mMin = 0, .mMax = 90, .mFlags = FieldInfo::Angle, .mTooltip = "The most a joint turns" } );
                reflection.Type<SpringBones>( "spring_bones" )
                    .Note( "On a skinned model: bones that swing after the rest - a cloak, a tail, hair" )
                    .Field<&SpringBones::mBones>( "bones",
                                                  { .mTooltip = "The first bone of each chain: all under it swings" } )
                    .Field<&SpringBones::mStiffness>( "stiffness", { .mMin = 0,
                                                                     .mMax = 1,
                                                                     .mFlags = FieldInfo::Slider,
                                                                     .mTooltip = "0 hangs loose, 1 keeps its shape" } )
                    .Field<&SpringBones::mDamping>( "damping", { .mMin = 0,
                                                                 .mMax = 1,
                                                                 .mFlags = FieldInfo::Slider,
                                                                 .mTooltip = "0 swings on and on, 1 stops at once" } )
                    .Field<&SpringBones::mGravity>( "gravity", { .mTooltip = "The share of the world's; 0 for none" } )
                    .Field<&SpringBones::mWind>( "wind",
                                                 { .mMin = 0, .mTooltip = "How much the level's wind takes it" } )
                    .Field<&SpringBones::mLimit>( "limit",
                                                  { .mMin = 0,
                                                    .mMax = 180,
                                                    .mFlags = FieldInfo::Angle,
                                                    .mTooltip = "How far a bone bends from the one it hangs from" } )
                    .Field<&SpringBones::mRadius>( "radius", { .mMin = 0,
                                                               .mTooltip = "Meters it keeps from the body: half the "
                                                                           "cloth's thickness" } )
                    .Field<&SpringBones::mCollides>(
                        "collides", { .mTooltip = "Kept out of the body it hangs on, and of the ground under it" } );
                componentTypes.Add<Animator>( "animation" );
                componentTypes.Add<FootIk>( "animation" );
                componentTypes.Add<LookAt>( "animation" );
                componentTypes.Add<Lean>( "animation" );
                componentTypes.Add<Flinch>( "animation" );
                componentTypes.Add<LimbIk>( "animation" );
                componentTypes.Add<SpringBones>( "animation" );
                componentTypes.Add<BoneAttachment>( "animation" );
            },
        .mCreate = [&assets]( World& world ) -> Scope<Module> { return CreateScope<Animation>( world, assets ); },
        .mScripts = &ScriptsOfAnimation,
        .mInEditor = true,
    };
}
}
