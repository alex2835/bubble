#include "pose_layers.hpp"
#include "bubble/types/algorithm.hpp"

namespace bubble
{
vector<f32> MaskWeights( const AnimationLayer& layer, const vector<ModelJoint>& joints, vector<string>& missing )
{
    if ( layer.mMask.empty() )
        return vector<f32>( joints.size(), 1.0f );
    for ( const AnimationMaskJoint& masked : layer.mMask )
        if ( ranges::find( joints, masked.mJoint, &ModelJoint::mName ) == joints.end() )
            missing.push_back( masked.mJoint );
    vector<f32> weights( joints.size(), 0.0f );
    for ( size_t j = 0; j < joints.size(); ++j )
    {
        const auto named = ranges::find( layer.mMask, joints[j].mName, &AnimationMaskJoint::mJoint );
        if ( named != layer.mMask.end() )
            weights[j] = named->mWeight;
        else if ( joints[j].mParent >= 0 )
            weights[j] = weights[static_cast<size_t>( joints[j].mParent )];
    }
    return weights;
}

void LayOver( span<JointPose> pose,
              span<const JointPose> over,
              span<const f32> weights,
              f32 weight,
              const vector<ModelJoint>& joints )
{
    // How each joint is turned in the model's space: in the pose as it
    // becomes, and in what is laid over it.
    vector<quat> turned( pose.size() );
    vector<quat> wanted( pose.size() );
    const quat still( 1.0f, 0.0f, 0.0f, 0.0f );
    for ( size_t j = 0; j < pose.size(); ++j )
    {
        const i32 parent = joints[j].mParent;
        const quat under = parent >= 0 ? turned[static_cast<size_t>( parent )] : still;
        wanted[j] = ( parent >= 0 ? wanted[static_cast<size_t>( parent )] : still ) * over[j].mRotation;
        if ( const f32 share = weights[j] * weight; share > 0 )
        {
            pose[j].mRotation =
                glm::normalize( glm::slerp( pose[j].mRotation, glm::inverse( under ) * wanted[j], share ) );
            pose[j].mTranslation = glm::mix( pose[j].mTranslation, over[j].mTranslation, share );
            pose[j].mScale = glm::mix( pose[j].mScale, over[j].mScale, share );
        }
        turned[j] = under * pose[j].mRotation;
    }
}

void LayOn( span<JointPose> pose,
            span<const JointPose> from,
            span<const JointPose> to,
            span<const f32> weights,
            f32 weight )
{
    const quat still( 1.0f, 0.0f, 0.0f, 0.0f );
    for ( size_t j = 0; j < pose.size(); ++j )
    {
        const f32 share = weights[j] * weight;
        if ( share <= 0 )
            continue;
        const quat turn = glm::inverse( from[j].mRotation ) * to[j].mRotation;
        pose[j].mRotation = glm::normalize( pose[j].mRotation * glm::slerp( still, turn, share ) );
        pose[j].mTranslation += ( to[j].mTranslation - from[j].mTranslation ) * share;
        pose[j].mScale += ( to[j].mScale - from[j].mScale ) * share;
    }
}
}
