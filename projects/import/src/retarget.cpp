#ifdef BUBBLE_IMPORT_MODELS
#include "retarget.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/matrix.hpp"
#include <ozz/animation/offline/raw_animation_utils.h>
#include <ozz/animation/runtime/skeleton.h>
#include <ozz/animation/runtime/skeleton_utils.h>

namespace bubble
{
namespace
{
using ozz::animation::offline::RawAnimation;

constexpr f32 cKeysPerSecond = 30.0f;
// Turned from each other by more than this, two skeletons do not face the
// same way: radians.
constexpr f32 cFacesOtherwise = 0.35f;

string Lower( string_view text )
{
    string lower( text );
    for ( char& c : lower )
        if ( c >= 'A' and c <= 'Z' )
            c = static_cast<char>( c - 'A' + 'a' );
    return lower;
}

// A name without what an exporter put before it: "mixamorig:Hips".
string_view Bare( string_view name )
{
    const size_t colon = name.find_last_of( ":|" );
    return colon == string_view::npos ? name : name.substr( colon + 1 );
}

vec3 PlaceOf( const mat4& pose )
{
    return vec3( pose[3] );
}

quat TurnOf( const mat4& pose )
{
    mat3 axes( pose );
    for ( i32 axis = 0; axis < 3; ++axis )
        axes[axis] = glm::normalize( axes[axis] );
    return glm::normalize( glm::quat_cast( axes ) );
}

// The shortest turn from one way to another, both of unit length.
quat Between( vec3 from, vec3 to )
{
    const f32 cosine = clamp( glm::dot( from, to ), -1.0f, 1.0f );
    const vec3 axis = glm::cross( from, to );
    if ( glm::length( axis ) < 1e-6f )
    {
        if ( cosine > 0 )
            return quat( 1.0f, 0.0f, 0.0f, 0.0f );
        const vec3 across = abs( from.x ) < 0.9f ? vec3( 1, 0, 0 ) : vec3( 0, 1, 0 );
        return glm::angleAxis( glm::pi<f32>(), glm::normalize( glm::cross( from, across ) ) );
    }
    return glm::angleAxis( acos( cosine ), glm::normalize( axis ) );
}

mat4 ToMat4( const ozz::math::Transform& transform )
{
    const quat turn( transform.rotation.w, transform.rotation.x, transform.rotation.y, transform.rotation.z );
    return glm::translate( mat4( 1.0f ),
                           vec3( transform.translation.x, transform.translation.y, transform.translation.z ) ) *
           glm::mat4_cast( turn ) *
           glm::scale( mat4( 1.0f ), vec3( transform.scale.x, transform.scale.y, transform.scale.z ) );
}

// A body's own axes at rest: across it from right to left, up it, ahead.
opt<mat3> TryBodyAxes( const vector<ModelJoint>& joints, const vector<mat4>& rest )
{
    opt<vec3> left;
    opt<vec3> right;
    opt<vec3> low;
    opt<vec3> high;
    for ( size_t j = 0; j < joints.size(); ++j )
    {
        const string part = BodyPart( joints[j].mName );
        if ( part == "left_upper_leg" )
            left = PlaceOf( rest[j] );
        else if ( part == "right_upper_leg" )
            right = PlaceOf( rest[j] );
        else if ( part == "hips" and not low )
            low = PlaceOf( rest[j] );
        else if ( ( part == "neck" or part == "head" ) and not high )
            high = PlaceOf( rest[j] );
    }
    if ( not left or not right or not low or not high )
        return nullopt;
    const vec3 up = *high - *low;
    vec3 across = *left - *right;
    if ( glm::length( up ) < 1e-6f or glm::length( across ) < 1e-6f )
        return nullopt;
    across = glm::normalize( across - glm::normalize( up ) * glm::dot( across, glm::normalize( up ) ) );
    return mat3( across, glm::normalize( up ), glm::cross( across, glm::normalize( up ) ) );
}

// How high the hips stand over what is lowest: a leg's length.
f32 HipsHeight( const vector<mat4>& rest, size_t hips, vec3 up )
{
    f32 lowest = glm::dot( PlaceOf( rest[hips] ), up );
    for ( const mat4& pose : rest )
        lowest = min( lowest, glm::dot( PlaceOf( pose ), up ) );
    return glm::dot( PlaceOf( rest[hips] ), up ) - lowest;
}

// The part a bone of an arm or a leg ends at: which way it points. Empty for
// any other.
string NextOfLimb( string_view part )
{
    for ( const auto& [bone, next] : { pair<string_view, string_view>{ "upper_arm", "lower_arm" },
                                       pair<string_view, string_view>{ "lower_arm", "hand" },
                                       pair<string_view, string_view>{ "upper_leg", "lower_leg" },
                                       pair<string_view, string_view>{ "lower_leg", "foot" } } )
        if ( part.ends_with( bone ) )
            return string( part.substr( 0, part.size() - bone.size() ) ) + string( next );
    return "";
}

string Names( const vector<ModelJoint>& joints )
{
    string names;
    for ( const ModelJoint& joint : joints )
        names += ( names.empty() ? "" : ", " ) + joint.mName;
    return names;
}
}

string BodyPart( string_view joint )
{
    const string name = Lower( Bare( joint ) );
    const auto has = [&name]( string_view part ) { return name.find( part ) != string::npos; };
    // What helps an artist and what ends a chain is no part of a body.
    if ( has( "twist" ) or has( "pole" ) or has( "target" ) or has( "_ik" ) or has( "ik_" ) or has( "_end" ) or
         name.ends_with( "end" ) )
        return "";
    string side;
    if ( has( "left" ) )
        side = "left_";
    else if ( has( "right" ) )
        side = "right_";
    else
    {
        // A letter of its own: "thigh_l", "l_thigh", "upperarm.R".
        string word;
        for ( const char c : name + "." )
        {
            if ( ( c >= 'a' and c <= 'z' ) or ( c >= '0' and c <= '9' ) )
            {
                word += c;
                continue;
            }
            if ( word == "l" )
                side = "left_";
            else if ( word == "r" )
                side = "right_";
            word.clear();
        }
    }
    if ( side.empty() )
    {
        if ( has( "hips" ) or has( "pelvis" ) or name == "hip" )
            return "hips";
        if ( has( "neck" ) )
            return "neck";
        if ( name == "head" )
            return "head";
        if ( has( "spine" ) or has( "chest" ) )
            return "spine";
        return "";
    }
    for ( const string_view finger : { "thumb", "index", "middle", "ring", "pinky", "little" } )
        if ( has( finger ) )
        {
            // Which of its joints: the last digit in the name.
            const size_t digit = name.find_last_of( "0123456789" );
            return format( "{}{}_{}", side, finger == "little" ? "pinky" : finger,
                           digit == string::npos ? '1' : name[digit] );
        }
    // The longer names first: a forearm is an arm too, an upper leg a leg.
    if ( has( "forearm" ) or has( "lowerarm" ) or has( "lower_arm" ) )
        return side + "lower_arm";
    if ( has( "upleg" ) or has( "upperleg" ) or has( "upper_leg" ) or has( "thigh" ) )
        return side + "upper_leg";
    if ( has( "toe" ) or has( "ball" ) )
        return side + "toe";
    if ( has( "leg" ) or has( "calf" ) or has( "shin" ) )
        return side + "lower_leg";
    if ( has( "foot" ) or has( "ankle" ) )
        return side + "foot";
    if ( has( "shoulder" ) or has( "clavicle" ) )
        return side + "shoulder";
    if ( has( "arm" ) )
        return side + "upper_arm";
    if ( has( "hand" ) or has( "wrist" ) )
        return side + "hand";
    return "";
}

vector<mat4> BindPose( const vector<ModelJoint>& joints )
{
    // A joint no skin is bound to has no bind of its own: it hangs from its
    // parent's as the file has it.
    vector<mat4> bind;
    for ( const ModelJoint& joint : joints )
    {
        const auto parent = static_cast<size_t>( max( joint.mParent, 0 ) );
        if ( joint.mInverseBind != mat4( 1.0f ) )
            bind.push_back( glm::inverse( joint.mInverseBind ) );
        else if ( joint.mParent < 0 )
            bind.push_back( joint.mRest );
        else
            bind.push_back( bind[parent] * glm::inverse( joints[parent].mRest ) * joint.mRest );
    }
    return bind;
}

vector<opt<u32>> MatchJoints( const vector<ModelJoint>& to, const vector<ModelJoint>& from )
{
    vector<opt<u32>> match( to.size() );
    const auto spineOf = []( const vector<ModelJoint>& joints ) {
        vector<u32> spine;
        for ( u32 j = 0; j < joints.size(); ++j )
            if ( BodyPart( joints[j].mName ) == "spine" )
                spine.push_back( j );
        return spine;
    };
    const vector<u32> spine = spineOf( to );
    const vector<u32> fromSpine = spineOf( from );
    for ( u32 j = 0; j < to.size(); ++j )
    {
        const string part = BodyPart( to[j].mName );
        if ( part == "spine" and not fromSpine.empty() )
        {
            // The last to the last: the arms hang from it.
            const auto place = static_cast<size_t>( ranges::find( spine, j ) - spine.begin() );
            const size_t last = fromSpine.size() - 1;
            match[j] =
                fromSpine[spine.size() == 1 ? last
                                            : ( place * last * 2 + spine.size() - 1 ) / ( ( spine.size() - 1 ) * 2 )];
            continue;
        }
        for ( u32 f = 0; f < from.size() and not match[j]; ++f )
            if ( Lower( Bare( from[f].mName ) ) == Lower( Bare( to[j].mName ) ) )
                match[j] = f;
        for ( u32 f = 0; f < from.size() and not match[j] and not part.empty(); ++f )
            if ( BodyPart( from[f].mName ) == part )
                match[j] = f;
    }
    return match;
}

expected<RawAnimation, string> TryRetarget( const RawAnimation& clip, const RetargetSide& from, const RetargetSide& to )
{
    const vector<opt<u32>> match = MatchJoints( to.mJoints, from.mJoints );
    const vector<mat4> fromRest = BindPose( from.mJoints );
    const vector<mat4> toRest = BindPose( to.mJoints );
    const size_t count = to.mJoints.size();
    // The hips carry the body; with none, the first joint they have both.
    opt<size_t> hipsMaybe;
    for ( size_t j = 0; j < count and not hipsMaybe; ++j )
        if ( match[j] and BodyPart( to.mJoints[j].mName ) == "hips" )
            hipsMaybe = j;
    for ( size_t j = 0; j < count and not hipsMaybe; ++j )
        if ( match[j] )
            hipsMaybe = j;
    if ( not hipsMaybe or ranges::count_if( match, []( const opt<u32>& joint ) { return joint.has_value(); } ) < 2 )
        return unexpected( format( "its skeleton has no body in common with this one (its joints: {}; this one's: {})",
                                   Names( from.mJoints ), Names( to.mJoints ) ) );
    const size_t hips = *hipsMaybe;

    // The one's space into the other's, when they stand or face otherwise.
    quat across( 1.0f, 0.0f, 0.0f, 0.0f );
    if ( const auto fromAxes = TryBodyAxes( from.mJoints, fromRest ), toAxes = TryBodyAxes( to.mJoints, toRest );
         fromAxes and toAxes )
        if ( const quat turn = glm::normalize( glm::quat_cast( *toAxes * glm::transpose( *fromAxes ) ) );
             2.0f * acos( min( abs( turn.w ), 1.0f ) ) > cFacesOtherwise )
            across = turn;

    // How each joint's rest is turned to point as its fellow's does: arms and
    // legs alone, whose rests are a T's or an A's, and the hands with them.
    vector<quat> aligned( count, quat( 1.0f, 0.0f, 0.0f, 0.0f ) );
    for ( size_t j = 0; j < count; ++j )
    {
        const string part = BodyPart( to.mJoints[j].mName );
        if ( part.ends_with( "foot" ) or part.ends_with( "toe" ) )
            continue;
        if ( to.mJoints[j].mParent >= 0 )
            aligned[j] = aligned[static_cast<size_t>( to.mJoints[j].mParent )];
        const string next = NextOfLimb( part );
        if ( next.empty() or not match[j] )
            continue;
        const auto ending =
            ranges::find_if( to.mJoints, [&]( const ModelJoint& joint ) { return BodyPart( joint.mName ) == next; } );
        const auto end = static_cast<size_t>( ending - to.mJoints.begin() );
        if ( end == count or not match[end] )
            continue;
        const vec3 way = aligned[j] * ( PlaceOf( toRest[end] ) - PlaceOf( toRest[j] ) );
        const vec3 wanted = across * ( PlaceOf( fromRest[*match[end]] ) - PlaceOf( fromRest[*match[j]] ) );
        if ( glm::length( way ) > 1e-6f and glm::length( wanted ) > 1e-6f )
            aligned[j] = Between( glm::normalize( way ), glm::normalize( wanted ) ) * aligned[j];
    }
    const vec3 up( 0.0f, 1.0f, 0.0f );
    const f32 fromHeight = HipsHeight( fromRest, *match[hips], glm::inverse( across ) * up );
    const f32 legs = fromHeight > 1e-6f ? HipsHeight( toRest, hips, up ) / fromHeight : 1.0f;

    RawAnimation made;
    made.name = clip.name;
    made.duration = clip.duration;
    made.tracks.resize( count );
    vector<ozz::math::Transform> rests;
    for ( size_t j = 0; j < count; ++j )
    {
        rests.push_back( ozz::animation::GetJointRestPoseLocalSpace( to.mSkeleton, static_cast<i32>( j ) ) );
        made.tracks[j].scales.push_back( { 0.0f, rests[j].scale } );
        if ( j != hips )
            made.tracks[j].translations.push_back( { 0.0f, rests[j].translation } );
        if ( not match[j] )
            made.tracks[j].rotations.push_back( { 0.0f, rests[j].rotation } );
    }

    vector<ozz::math::Transform> locals( from.mJoints.size() );
    vector<mat4> played( from.mJoints.size() );
    vector<mat4> poses( count );
    const auto keys = max( static_cast<u32>( ceil( clip.duration * cKeysPerSecond ) ), 1u );
    for ( u32 key = 0; key <= keys; ++key )
    {
        // Rounded, the last could come past the end, which ozz refuses.
        const f32 time = min( clip.duration * static_cast<f32>( key ) / static_cast<f32>( keys ), clip.duration );
        ozz::animation::offline::SampleAnimation( clip, time, ozz::make_span( locals ) );
        for ( size_t j = 0; j < played.size(); ++j )
        {
            const i32 parent = from.mJoints[j].mParent;
            played[j] = parent >= 0 ? played[static_cast<size_t>( parent )] * ToMat4( locals[j] ) : ToMat4( locals[j] );
        }
        for ( size_t j = 0; j < count; ++j )
        {
            const i32 parent = to.mJoints[j].mParent;
            const mat4 over = parent >= 0 ? poses[static_cast<size_t>( parent )] : mat4( 1.0f );
            ozz::math::Transform local = rests[j];
            if ( match[j] )
            {
                const u32 fellow = *match[j];
                const quat turned = across * TurnOf( played[fellow] ) * glm::inverse( TurnOf( fromRest[fellow] ) ) *
                                    glm::inverse( across );
                const quat turn =
                    glm::normalize( glm::inverse( TurnOf( over ) ) * turned * aligned[j] * TurnOf( toRest[j] ) );
                local.rotation = ozz::math::Quaternion( turn.x, turn.y, turn.z, turn.w );
                made.tracks[j].rotations.push_back( { time, local.rotation } );
            }
            if ( j == hips )
            {
                const vec3 travel = across * ( PlaceOf( played[*match[j]] ) - PlaceOf( fromRest[*match[j]] ) );
                const vec3 at( glm::inverse( over ) * vec4( PlaceOf( toRest[j] ) + travel * legs, 1.0f ) );
                local.translation = ozz::math::Float3( at.x, at.y, at.z );
                made.tracks[j].translations.push_back( { time, local.translation } );
            }
            poses[j] = over * ToMat4( local );
        }
    }
    if ( not made.Validate() )
        return unexpected( format( "its clip {} is not one ozz takes, on this one's skeleton", made.name.c_str() ) );
    return made;
}
}
#endif
