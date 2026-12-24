#include "spring_bones.hpp"
#include "bubble/types/algorithm.hpp"

namespace bubble
{
namespace
{
vec3 PlaceOf( const mat4& pose )
{
    return vec3( pose[3] );
}

// The turn that takes one way to another, both of unit length.
quat Between( vec3 from, vec3 to )
{
    const f32 cosine = glm::dot( from, to );
    if ( cosine > 1.0f - 1e-6f )
        return quat( 1.0f, 0.0f, 0.0f, 0.0f );
    if ( cosine < -1.0f + 1e-6f )
    {
        const vec3 across = abs( from.x ) < 0.9f ? vec3( 1, 0, 0 ) : vec3( 0, 1, 0 );
        return glm::angleAxis( glm::pi<f32>(), glm::normalize( glm::cross( from, across ) ) );
    }
    return glm::angleAxis( acos( clamp( cosine, -1.0f, 1.0f ) ), glm::normalize( glm::cross( from, to ) ) );
}

// `way` brought to no more than `limit` from `rest`, both of unit length.
vec3 Within( vec3 way, vec3 rest, f32 limit )
{
    const f32 angle = acos( clamp( glm::dot( way, rest ), -1.0f, 1.0f ) );
    if ( angle <= limit )
        return way;
    const vec3 axis = glm::cross( rest, way );
    const f32 sine = glm::length( axis );
    return sine > 1e-5f ? glm::angleAxis( limit, axis / sine ) * rest : rest;
}

vec3 OutOf( const WorldCapsule& capsule, vec3 point, f32 radius )
{
    const vec3 along = capsule.mTo - capsule.mFrom;
    const f32 length2 = glm::dot( along, along );
    const f32 share = length2 > 0 ? clamp( glm::dot( point - capsule.mFrom, along ) / length2, 0.0f, 1.0f ) : 0.0f;
    const vec3 nearest = capsule.mFrom + along * share;
    const vec3 off = point - nearest;
    const f32 distance = glm::length( off );
    const f32 least = capsule.mRadius + radius;
    return distance >= least or distance < 1e-6f ? point : nearest + off * ( least / distance );
}

// The turn of a pose, its scale left out.
quat TurnOf( const mat4& pose )
{
    mat3 axes( pose );
    for ( i32 axis = 0; axis < 3; ++axis )
        axes[axis] = glm::normalize( axes[axis] );
    return glm::normalize( glm::quat_cast( axes ) );
}

// What a wind of a meter a second pushes with, meters a second each second.
constexpr f32 cWindPush = 1.6f;
// A step no longer than this, seconds.
constexpr f32 cStep = 1.0f / 60.0f;
// How many times a step the bones pull at each other.
constexpr u32 cPulls = 8;
// A frame longer than this swings no further.
constexpr f32 cLongest = 0.1f;
// Put somewhere, rather than gone there, meters in a frame.
constexpr f32 cJump = 2.0f;
}

vector<SpringJoint> FindSprings( const vector<ModelJoint>& joints,
                                 const vector<string>& bones,
                                 vector<string>& missing )
{
    vector<bool> swings( joints.size(), false );
    for ( const string& bone : bones )
    {
        const auto found = ranges::find( joints, bone, &ModelJoint::mName );
        if ( found == joints.end() )
            missing.push_back( bone );
        else
            swings[static_cast<size_t>( found - joints.begin() )] = true;
    }
    vector<SpringJoint> chain;
    for ( size_t j = 0; j < joints.size(); ++j )
    {
        const i32 parent = joints[j].mParent;
        if ( parent >= 0 and swings[static_cast<size_t>( parent )] )
            swings[j] = true;
        if ( not swings[j] )
            continue;
        const mat4 toJoint = glm::inverse( joints[j].mRest );
        const vec3 at = PlaceOf( joints[j].mRest );
        opt<vec3> tipMaybe;
        for ( size_t child = j + 1; child < joints.size() and not tipMaybe; ++child )
            if ( joints[child].mParent == static_cast<i32>( j ) and
                 glm::distance( PlaceOf( joints[child].mRest ), at ) > 1e-5f )
                tipMaybe = PlaceOf( joints[child].mRest );
        if ( not tipMaybe )
            tipMaybe = parent >= 0 ? at * 2.0f - PlaceOf( joints[static_cast<size_t>( parent )].mRest )
                                   : at - vec3( 0.0f, 0.1f, 0.0f );
        if ( glm::distance( *tipMaybe, at ) <= 1e-5f )
            continue;
        SpringJoint joint{ .mJoint = static_cast<u32>( j ), .mTip = vec3( toJoint * vec4( *tipMaybe, 1.0f ) ) };
        for ( size_t before = 0; before < chain.size(); ++before )
            if ( parent == static_cast<i32>( chain[before].mJoint ) and
                 glm::distance( vec3( joints[chain[before].mJoint].mRest * vec4( chain[before].mTip, 1.0f ) ), at ) <
                     1e-4f )
                joint.mHeldBy = static_cast<i32>( before );
        chain.push_back( joint );
    }
    return chain;
}

vector<BodyCapsule> CapsulesOf( const ModelAsset& model, const vector<SpringJoint>& springs )
{
    const vector<ModelJoint>& joints = model.mJoints;
    vector<bool> left( joints.size(), false );
    for ( const SpringJoint& spring : springs )
    {
        left[spring.mJoint] = true;
        if ( const i32 parent = joints[spring.mJoint].mParent; parent >= 0 )
            left[static_cast<size_t>( parent )] = true;
    }
    // Each bone to the joint farthest on from it, and how far its skin is.
    vector<BodyCapsule> capsules( joints.size() );
    for ( size_t j = 0; j < joints.size(); ++j )
    {
        capsules[j].mJoint = static_cast<u32>( j );
        if ( const i32 parent = joints[j].mParent; parent >= 0 )
        {
            const vec3 tip( glm::inverse( joints[static_cast<size_t>( parent )].mRest ) * joints[j].mRest[3] );
            BodyCapsule& bone = capsules[static_cast<size_t>( parent )];
            if ( glm::length( tip ) > glm::length( bone.mTo ) )
                bone.mTo = tip;
        }
    }
    vector<f32> sums( joints.size(), 0.0f );
    vector<u32> counts( joints.size(), 0 );
    for ( const ModelMesh& mesh : model.mMeshes )
        for ( size_t v = 0; v < mesh.mSkin.size() and v < mesh.mVertices.size(); ++v )
        {
            const ModelSkinVertex& skin = mesh.mSkin[v];
            i32 most = 0;
            for ( i32 slot = 1; slot < 4; ++slot )
                if ( skin.mWeights[slot] > skin.mWeights[most] )
                    most = slot;
            const u32 joint = skin.mJoints[static_cast<size_t>( most )];
            if ( joint >= joints.size() )
                continue;
            const vec3 at( joints[joint].mInverseBind * vec4( mesh.mVertices[v].mPosition, 1.0f ) );
            const vec3 along = capsules[joint].mTo;
            const f32 length2 = glm::dot( along, along );
            const f32 share = length2 > 0 ? clamp( glm::dot( at, along ) / length2, 0.0f, 1.0f ) : 0.0f;
            sums[joint] += glm::distance( at, along * share );
            ++counts[joint];
        }
    vector<BodyCapsule> kept;
    for ( size_t j = 0; j < joints.size(); ++j )
        if ( counts[j] > 0 and not left[j] )
        {
            capsules[j].mRadius = sums[j] / static_cast<f32>( counts[j] );
            kept.push_back( capsules[j] );
        }
    return kept;
}

void SwingBones( const SpringBones& springs,
                 const vector<ModelJoint>& joints,
                 const vector<SpringJoint>& chain,
                 span<const WorldCapsule> capsules,
                 const SpringAir& air,
                 const mat4& world,
                 f32 dt,
                 span<mat4> poses,
                 SpringState& state )
{
    const vec3 place = PlaceOf( world );
    if ( state.mTips.size() != chain.size() )
    {
        state.mTips.clear();
        for ( const SpringJoint& joint : chain )
            state.mTips.push_back( vec3( world * poses[joint.mJoint] * vec4( joint.mTip, 1.0f ) ) );
        state.mSpeeds.assign( chain.size(), vec3( 0.0f ) );
    }
    else if ( glm::distance( place, state.mPlace ) > cJump )
        for ( vec3& tip : state.mTips )
            tip += place - state.mPlace;
    state.mPlace = place;

    // Each joint as the clips have it from the one it hangs from; what hangs
    // from a bone that swung follows it so.
    vector<mat4> locals( poses.size() );
    vector<bool> follows( poses.size(), false );
    for ( size_t j = 0; j < poses.size(); ++j )
        locals[j] = joints[j].mParent >= 0 ? glm::inverse( poses[static_cast<size_t>( joints[j].mParent )] ) * poses[j]
                                           : poses[j];
    const mat4 toModel = glm::inverse( world );
    const quat turnToModel = TurnOf( toModel );
    const f32 pull = clamp( springs.mStiffness, 0.0f, 1.0f ) * 400.0f;
    const f32 drag = clamp( springs.mDamping, 0.0f, 1.0f ) * 20.0f;
    const vec3 pushed = air.mGravity * springs.mGravity + air.mWind * springs.mWind * cWindPush;
    const f32 time = min( dt, cLongest );
    const auto steps = static_cast<u32>( ceil( time / cStep - 1e-3f ) );
    const f32 h = steps > 0 ? time / static_cast<f32>( steps ) : 0.0f;

    struct Link
    {
        vec3 mFrom{ 0.0f };
        vec3 mRest{ 0.0f };
        f32 mLength = 0;
    };
    vector<Link> links( chain.size() );
    // The poses from where the bones' ends are, the first bone to the last:
    // `place` gives each its end, told where it hangs from and would rest.
    const auto lay = [&]( const auto& place ) {
        size_t next = 0;
        ranges::fill( follows, false );
        for ( size_t j = 0; j < poses.size(); ++j )
        {
            const i32 parent = joints[j].mParent;
            const bool swings = next < chain.size() and chain[next].mJoint == j;
            if ( not swings and ( parent < 0 or not follows[static_cast<size_t>( parent )] ) )
                continue;
            follows[j] = true;
            poses[j] = parent >= 0 ? poses[static_cast<size_t>( parent )] * locals[j] : locals[j];
            if ( not swings )
                continue;
            const size_t at = next++;
            Link& link = links[at];
            link.mFrom = vec3( world * poses[j][3] );
            link.mRest = vec3( world * poses[j] * vec4( chain[at].mTip, 1.0f ) );
            link.mLength = glm::distance( link.mRest, link.mFrom );
            if ( link.mLength < 1e-6f )
                continue;
            const vec3 restWay = ( link.mRest - link.mFrom ) / link.mLength;
            const vec3 way = place( at, link, restWay ) - link.mFrom;
            if ( glm::length( way ) < 1e-6f )
                continue;
            const quat turn = Between( glm::normalize( turnToModel * restWay ), glm::normalize( turnToModel * way ) );
            const vec3 about = PlaceOf( poses[j] );
            poses[j] = glm::translate( mat4( 1.0f ), about ) * glm::mat4_cast( turn ) *
                       glm::translate( mat4( 1.0f ), -about ) * poses[j];
        }
    };
    const auto held = [&]( const Link& link, vec3 restWay, vec3 point ) {
        const vec3 way = point - link.mFrom;
        const f32 far = glm::length( way );
        return link.mFrom + Within( far > 1e-6f ? way / far : restWay, restWay, springs.mLimit ) * link.mLength;
    };

    // Where they hang from now, their ends still where they were; all there
    // is to do in a paused world.
    lay( [&]( size_t at, const Link& link, vec3 restWay ) { return held( link, restWay, state.mTips[at] ); } );
    vector<vec3> ends( chain.size() );
    for ( u32 step = 0; step < steps; ++step )
    {
        for ( size_t at = 0; at < chain.size(); ++at )
        {
            vec3& speed = state.mSpeeds[at];
            speed = ( speed + ( ( links[at].mRest - state.mTips[at] ) * pull + pushed ) * h ) / ( 1.0f + drag * h );
            ends[at] = state.mTips[at] + speed * h;
        }
        // Each pulls at the one it hangs from as much as that at it: were it
        // but led, a shake would grow from bone to bone, as along a whip.
        for ( u32 pulls = 0; pulls < cPulls; ++pulls )
            for ( size_t at = 0; at < chain.size(); ++at )
            {
                const i32 by = chain[at].mHeldBy;
                const vec3 from = by >= 0 ? ends[static_cast<size_t>( by )] : links[at].mFrom;
                const vec3 way = ends[at] - from;
                const f32 far = glm::length( way );
                if ( far < 1e-6f )
                    continue;
                const vec3 off = way * ( ( far - links[at].mLength ) / far );
                if ( by >= 0 )
                {
                    ends[at] -= off * 0.5f;
                    ends[static_cast<size_t>( by )] += off * 0.5f;
                }
                else
                    ends[at] -= off;
            }
        lay( [&]( size_t at, const Link& link, vec3 restWay ) {
            const vec3 free = held( link, restWay, ends[at] );
            vec3 out = free;
            for ( const WorldCapsule& capsule : capsules )
                out = OutOf( capsule, out, springs.mRadius );
            if ( air.mFloorMaybe )
            {
                const SpringFloor& floor = *air.mFloorMaybe;
                out += floor.mNormal * max( springs.mRadius - glm::dot( out - floor.mPoint, floor.mNormal ), 0.0f );
            }
            out = held( link, restWay, out );
            // As it went, whatever held it; but a body it was put out of
            // stops it rather than throws it off.
            vec3& speed = state.mSpeeds[at];
            speed = ( free - state.mTips[at] ) / h;
            const vec3 put = out - free;
            if ( const f32 much = glm::length( put ); much > 1e-6f )
                speed -= put / much * min( glm::dot( speed, put / much ), 0.0f );
            state.mTips[at] = out;
            return out;
        } );
    }
}
}
