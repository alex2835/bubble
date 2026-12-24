#include "step_blend.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scene/scene.hpp"
#include "bubble/types/algorithm.hpp"

namespace bubble
{
namespace
{
// Farther than this in one step - 300 metres a second - it was put there,
// not moved: a respawn does not slide across the level.
constexpr f32 cJump = 5.0f;
// Angles that turned less than this in a step are eased as angles, keeping
// how they are written; past it they may have flipped to other angles of
// nearly the same turn, and the turns are eased.
constexpr f32 cSmallTurn = 0.5f;

bool Same( const Transform& a, const Transform& b )
{
    return a.mPosition == b.mPosition and a.mRotation == b.mRotation and a.mScale == b.mScale;
}

vec3 AnglesBetween( const Transform& before, const Transform& after, f32 alpha )
{
    const vec3 turned = glm::abs( after.mRotation - before.mRotation );
    if ( max( turned.x, max( turned.y, turned.z ) ) < cSmallTurn )
        return glm::mix( before.mRotation, after.mRotation, alpha );
    return AnglesOf( glm::slerp( RotationOf( before ), RotationOf( after ), alpha ) );
}

mat4 Between( const mat4& before, const mat4& after, f32 alpha )
{
    const quat turn = glm::slerp( glm::quat_cast( mat3( before ) ), glm::quat_cast( mat3( after ) ), alpha );
    mat4 between = glm::mat4_cast( turn );
    between[3] = glm::mix( before[3], after[3], alpha );
    return between;
}
}

void StepBlend::Before( const Scene& scene )
{
    BUBBLE_PROFILE_ZONE();
    mWas.clear();
    mPut.clear();
    mOffsetsWere.clear();
    scene.ForEach<Transform>( [&]( Entity entity, const Transform& transform ) {
        mWas.push_back( Was{ entity, ParentOf( scene, entity ), transform } );
    } );
    scene.ForEach<ParentOffset>(
        [&]( Entity entity, const ParentOffset& offset ) { mOffsetsWere.emplace_back( entity, offset.mMatrix ); } );
}

void StepBlend::After( const Scene& scene )
{
    BUBBLE_PROFILE_ZONE();
    Clear();
    for ( const Was& was : mWas )
    {
        const auto nowMaybe = scene.Alive( was.mEntity ) ? scene.TryGet<Transform>( was.mEntity ) : nullopt;
        // Under another parent its place is told from elsewhere: nothing
        // lies between the two.
        if ( not nowMaybe or Same( was.mTransform, *nowMaybe ) or ParentOf( scene, was.mEntity ) != was.mParent or
             glm::distance( was.mTransform.mPosition, nowMaybe->mPosition ) > cJump or
             ranges::contains( mPut, was.mEntity ) )
            continue;
        mMoves.mTransforms.push_back( { was.mEntity, was.mTransform, *nowMaybe } );
    }
    for ( const auto& [entity, matrix] : mOffsetsWere )
        if ( const auto nowMaybe = scene.Alive( entity ) ? scene.TryGet<ParentOffset>( entity ) : nullopt;
             nowMaybe and nowMaybe->mMatrix != matrix )
            mMoves.mOffsets.push_back( { entity, matrix, nowMaybe->mMatrix } );
}

void StepBlend::Put( Entity entity )
{
    mPut.push_back( entity );
    erase_if( mMoves.mTransforms, [&]( const StepMoves::MovedTransform& moved ) { return moved.mEntity == entity; } );
}

void StepBlend::Clear()
{
    mMoves.mTransforms.clear();
    mMoves.mOffsets.clear();
}

void StepBlend::Show( Scene& scene, f32 alpha )
{
    mShowing = true;
    mShownTransforms.clear();
    mShownOffsets.clear();
    for ( const StepMoves::MovedTransform& moved : mMoves.mTransforms )
    {
        const auto transformMaybe = scene.Alive( moved.mEntity ) ? scene.TryGet<Transform>( moved.mEntity ) : nullopt;
        if ( not transformMaybe )
            continue;
        // A field set since the step is where it was set to.
        Transform& transform = *transformMaybe;
        const Transform truth = transform;
        if ( truth.mPosition == moved.mAfter.mPosition )
            transform.mPosition = glm::mix( moved.mBefore.mPosition, moved.mAfter.mPosition, alpha );
        if ( truth.mRotation == moved.mAfter.mRotation and moved.mBefore.mRotation != moved.mAfter.mRotation )
            transform.mRotation = AnglesBetween( moved.mBefore, moved.mAfter, alpha );
        if ( truth.mScale == moved.mAfter.mScale )
            transform.mScale = glm::mix( moved.mBefore.mScale, moved.mAfter.mScale, alpha );
        mShownTransforms.push_back( { moved.mEntity, transform, truth } );
    }
    for ( const StepMoves::MovedOffset& moved : mMoves.mOffsets )
    {
        const auto offsetMaybe = scene.Alive( moved.mEntity ) ? scene.TryGet<ParentOffset>( moved.mEntity ) : nullopt;
        if ( not offsetMaybe or offsetMaybe->mMatrix != moved.mAfter )
            continue;
        offsetMaybe->mMatrix = Between( moved.mBefore, moved.mAfter, alpha );
        mShownOffsets.push_back( { moved.mEntity, offsetMaybe->mMatrix, moved.mAfter } );
    }
}

void StepBlend::Hide( Scene& scene )
{
    mShowing = false;
    for ( const ShownTransform& shown : mShownTransforms )
    {
        const auto transformMaybe = scene.Alive( shown.mEntity ) ? scene.TryGet<Transform>( shown.mEntity ) : nullopt;
        if ( not transformMaybe )
            continue;
        // Otherwise than it was shown, the frame's code wrote it.
        if ( transformMaybe->mPosition == shown.mShown.mPosition )
            transformMaybe->mPosition = shown.mTrue.mPosition;
        if ( transformMaybe->mRotation == shown.mShown.mRotation )
            transformMaybe->mRotation = shown.mTrue.mRotation;
        if ( transformMaybe->mScale == shown.mShown.mScale )
            transformMaybe->mScale = shown.mTrue.mScale;
    }
    for ( const ShownOffset& shown : mShownOffsets )
        if ( const auto offsetMaybe =
                 scene.Alive( shown.mEntity ) ? scene.TryGet<ParentOffset>( shown.mEntity ) : nullopt;
             offsetMaybe and offsetMaybe->mMatrix == shown.mShown )
            offsetMaybe->mMatrix = shown.mTrue;
}
}
