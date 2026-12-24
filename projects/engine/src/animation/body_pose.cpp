#include "body_pose.hpp"
#include "bubble/types/algorithm.hpp"

namespace bubble
{
namespace
{
constexpr vec3 cUp( 0.0f, 1.0f, 0.0f );
constexpr f32 cGravity = 9.8f;

// The share of the way gone in dt toward something `rate` times a second.
f32 Toward( f32 rate, f32 dt )
{
    return 1.0f - exp( -rate * dt );
}

vec3 PlaceOf( const mat4& pose )
{
    return vec3( pose[3] );
}

// How a pose is turned, whatever its scale.
quat TurnOf( const mat4& pose )
{
    return glm::normalize( glm::quat_cast( mat3( glm::normalize( vec3( pose[0] ) ), glm::normalize( vec3( pose[1] ) ),
                                                 glm::normalize( vec3( pose[2] ) ) ) ) );
}

// The shortest turn from one direction to another.
quat Between( vec3 from, vec3 to )
{
    const f32 cosine = glm::dot( from, to );
    if ( cosine < -0.9999f )
        return glm::angleAxis( glm::pi<f32>(),
                               glm::normalize( abs( from.x ) < 0.9f ? glm::cross( from, vec3( 1.0f, 0.0f, 0.0f ) )
                                                                    : glm::cross( from, vec3( 0.0f, 0.0f, 1.0f ) ) ) );
    const vec3 axis = glm::cross( from, to );
    return glm::normalize( quat( 1.0f + cosine, axis.x, axis.y, axis.z ) );
}

// A joint and all that hangs from it - a joint lies after the one it hangs
// from -, turned about a point.
void Turn( BodyFrame& frame, i32 joint, const quat& turn, vec3 about )
{
    const mat4 moved =
        glm::translate( mat4( 1.0f ), about ) * glm::mat4_cast( turn ) * glm::translate( mat4( 1.0f ), -about );
    const auto first = static_cast<size_t>( joint );
    vector<bool> hangs( frame.mPoses.size(), false );
    hangs[first] = true;
    frame.mPoses[first] = moved * frame.mPoses[first];
    for ( size_t j = first + 1; j < frame.mPoses.size(); ++j )
        if ( const i32 parent = frame.mJoints[j].mParent; parent >= joint and hangs[static_cast<size_t>( parent )] )
        {
            hangs[j] = true;
            frame.mPoses[j] = moved * frame.mPoses[j];
        }
}

string Lowered( string_view name )
{
    string lowered( name );
    for ( char& c : lowered )
        c = c >= 'A' and c <= 'Z' ? static_cast<char>( c - 'A' + 'a' ) : c;
    return lowered;
}
}

// The knee opens or closes in the plane it bends in, then the hip swings the
// whole.
void ReachWithLimb( BodyFrame& frame, const BodyJoints::Leg& leg, vec3 target, vec3 bend )
{
    const auto at = [&]( i32 joint ) { return PlaceOf( frame.mPoses[static_cast<size_t>( joint )] ); };
    const vec3 hip = at( leg.mHip );
    const vec3 knee = at( leg.mKnee );
    const vec3 foot = at( leg.mFoot );
    const f32 thigh = glm::length( knee - hip );
    const f32 shin = glm::length( foot - knee );
    if ( thigh < 1e-5f or shin < 1e-5f or glm::length( target - hip ) < 1e-5f )
        return;
    const quat footTurn = TurnOf( frame.mPoses[static_cast<size_t>( leg.mFoot )] );
    // Never quite straight: a knee locked snaps as it unlocks.
    const f32 reach = clamp( glm::length( target - hip ), abs( thigh - shin ) + 1e-4f, ( thigh + shin ) * 0.9995f );

    const vec3 toHip = ( hip - knee ) / thigh;
    const vec3 toFoot = ( foot - knee ) / shin;
    vec3 axis = glm::cross( toHip, toFoot );
    // Straight as it is: it bends the way it is told.
    if ( glm::length( axis ) < 1e-3f )
        axis = glm::cross( toHip, -bend );
    if ( glm::length( axis ) > 1e-5f )
    {
        const f32 now = acos( clamp( glm::dot( toHip, toFoot ), -1.0f, 1.0f ) );
        const f32 wanted =
            acos( clamp( ( thigh * thigh + shin * shin - reach * reach ) / ( 2.0f * thigh * shin ), -1.0f, 1.0f ) );
        Turn( frame, leg.mKnee, glm::angleAxis( wanted - now, glm::normalize( axis ) ), knee );
    }
    const vec3 came = at( leg.mFoot ) - hip;
    if ( glm::length( came ) > 1e-5f )
        Turn( frame, leg.mHip, Between( glm::normalize( came ), glm::normalize( target - hip ) ), hip );
    Turn( frame, leg.mFoot, footTurn * glm::inverse( TurnOf( frame.mPoses[static_cast<size_t>( leg.mFoot )] ) ),
          at( leg.mFoot ) );
}

void ReachForTarget( const LimbIk& ik, i32 joint, const mat4& target, vec3 forward, BodyFrame& frame )
{
    const f32 weight = clamp( ik.mWeight, 0.0f, 1.0f );
    const auto parentOf = [&]( i32 at ) { return at >= 0 ? frame.mJoints[static_cast<size_t>( at )].mParent : -1; };
    const BodyJoints::Leg limb{
        .mFoot = joint, .mKnee = parentOf( joint ), .mHip = parentOf( parentOf( joint ) ), .mToe = -1, .mHeight = 0
    };
    if ( weight < 1e-3f or limb.mHip < 0 )
        return;
    const auto at = static_cast<size_t>( joint );
    // A knee goes forward and an elbow back.
    const string name = Lowered( frame.mJoints[at].mName );
    const bool leg = name.find( "foot" ) != string::npos or name.find( "ankle" ) != string::npos;
    ReachWithLimb( frame, limb, glm::mix( PlaceOf( frame.mPoses[at] ), PlaceOf( target ), weight ),
                   leg ? forward : -forward );
    if ( ik.mTurn )
    {
        const quat wanted = TurnOf( target ) * TurnOf( frame.mJoints[at].mRest );
        const quat turn = wanted * glm::inverse( TurnOf( frame.mPoses[at] ) );
        Turn( frame, joint, glm::slerp( quat( 1.0f, 0.0f, 0.0f, 0.0f ), turn, weight ), PlaceOf( frame.mPoses[at] ) );
    }
}

void Strike( const Flinch& flinch, vec3 point, vec3 impulse, const BodyFrame& frame, BodyState& state )
{
    const auto placeOf = [&]( size_t joint ) {
        return vec3( frame.mWorld * vec4( PlaceOf( frame.mPoses[joint] ), 1.0f ) );
    };
    // The bone it lands on: from a joint to one that hangs from it.
    opt<size_t> struckMaybe;
    f32 nearest = 0;
    for ( size_t j = 0; j < frame.mPoses.size(); ++j )
    {
        const i32 parent = frame.mJoints[j].mParent;
        if ( parent < 0 )
            continue;
        const vec3 from = placeOf( static_cast<size_t>( parent ) );
        const vec3 along = placeOf( j ) - from;
        const f32 length2 = glm::dot( along, along );
        const f32 share = length2 > 0 ? clamp( glm::dot( point - from, along ) / length2, 0.0f, 1.0f ) : 0.0f;
        const f32 distance = glm::length( from + along * share - point );
        if ( not struckMaybe or distance < nearest )
        {
            struckMaybe = static_cast<size_t>( parent );
            nearest = distance;
        }
    }
    if ( not struckMaybe )
        return;
    // What a joint turns at, kg m^2, and the whole man, kg.
    constexpr f32 cInertia = 3.0f;
    constexpr f32 cMass = 35.0f;
    const vec3 blow = impulse * flinch.mAmount;
    const quat toModel = glm::inverse( TurnOf( frame.mWorld ) );
    // It and the joints over it, but the pelvis: that one moves.
    constexpr u32 cJoints = 5;
    size_t at = *struckMaybe;
    for ( u32 up = 0; up < cJoints and frame.mJoints[at].mParent >= 0; ++up )
    {
        const vec3 spin = toModel * ( glm::cross( point - placeOf( at ), blow ) / cInertia );
        const auto joint = static_cast<u32>( at );
        const auto place = ranges::lower_bound( state.mStruck, joint, {}, &StruckJoint::mJoint );
        if ( place != state.mStruck.end() and place->mJoint == joint )
            place->mSpin += spin;
        else
            state.mStruck.insert( place, StruckJoint{ .mJoint = joint, .mTurn = vec3( 0.0f ), .mSpin = spin } );
        at = static_cast<size_t>( frame.mJoints[at].mParent );
    }
    state.mShiftSpeed += vec3( blow.x, 0.0f, blow.z ) / cMass;
}

void GiveWay( const Flinch& flinch, OptRef<const BodyJoints> feetMaybe, BodyFrame& frame, BodyState& state )
{
    // A spring that is nearly still by the time it was given, a little over
    // its place and back on the way.
    const f32 pull = 7.0f / max( flinch.mTime, 0.05f );
    constexpr f32 cHeld = 0.7f;
    const u32 steps = static_cast<u32>( ceil( min( frame.mDt, 0.25f ) * 240.0f ) );
    const f32 h = steps > 0 ? min( frame.mDt, 0.25f ) / static_cast<f32>( steps ) : 0.0f;
    const auto swing = [&]( vec3& way, vec3& speed ) {
        for ( u32 step = 0; step < steps; ++step )
        {
            speed += ( -way * pull * pull - speed * 2.0f * cHeld * pull ) * h;
            way += speed * h;
        }
    };
    for ( StruckJoint& struck : state.mStruck )
    {
        swing( struck.mTurn, struck.mSpin );
        const f32 angle = glm::length( struck.mTurn );
        if ( angle > flinch.mLimit and angle > 0 )
            struck.mTurn *= max( flinch.mLimit, 0.0f ) / angle;
        const f32 turned = glm::length( struck.mTurn );
        if ( turned > 1e-5f and struck.mJoint < frame.mPoses.size() )
            Turn( frame, static_cast<i32>( struck.mJoint ), glm::angleAxis( turned, struck.mTurn / turned ),
                  PlaceOf( frame.mPoses[struck.mJoint] ) );
    }
    erase_if( state.mStruck, []( const StruckJoint& struck ) {
        return glm::length( struck.mTurn ) < 1e-4f and glm::length( struck.mSpin ) < 1e-3f;
    } );

    swing( state.mShift, state.mShiftSpeed );
    if ( not feetMaybe or glm::length( state.mShift ) < 1e-5f )
        return;
    array<vec3, 2> feet{};
    for ( size_t side = 0; side < 2; ++side )
        if ( feetMaybe->mLegs[side].mHip >= 0 )
            feet[side] = PlaceOf( frame.mPoses[static_cast<size_t>( feetMaybe->mLegs[side].mFoot )] );
    const vec3 shift( glm::inverse( frame.mWorld ) * vec4( state.mShift, 0.0f ) );
    for ( mat4& pose : frame.mPoses )
        pose[3] += vec4( shift, 0.0f );
    for ( size_t side = 0; side < 2; ++side )
        if ( feetMaybe->mLegs[side].mHip >= 0 )
            ReachWithLimb( frame, feetMaybe->mLegs[side], feet[side], feetMaybe->mForward );
}

BodyJoints FindBodyJoints( const vector<ModelJoint>& joints,
                           string_view leftFoot,
                           string_view rightFoot,
                           string_view head,
                           vector<string>& missing )
{
    BodyJoints body;
    const auto find = [&]( string_view name ) -> i32 {
        const auto found = ranges::find( joints, name, &ModelJoint::mName );
        if ( found != joints.end() )
            return static_cast<i32>( found - joints.begin() );
        missing.emplace_back( name );
        return -1;
    };
    const auto parentOf = [&]( i32 joint ) { return joint >= 0 ? joints[static_cast<size_t>( joint )].mParent : -1; };
    const array<string_view, 2> feet{ leftFoot, rightFoot };
    vec3 forward( 0.0f );
    for ( size_t side = 0; side < 2; ++side )
    {
        if ( feet[side].empty() )
            continue;
        BodyJoints::Leg& leg = body.mLegs[side];
        leg.mFoot = find( feet[side] );
        leg.mKnee = parentOf( leg.mFoot );
        leg.mHip = parentOf( leg.mKnee );
        if ( leg.mFoot < 0 )
            continue;
        const vec3 at = PlaceOf( joints[static_cast<size_t>( leg.mFoot )].mRest );
        leg.mHeight = at.y;
        for ( size_t j = static_cast<size_t>( leg.mFoot ) + 1; j < joints.size() and leg.mToe < 0; ++j )
            if ( joints[j].mParent == leg.mFoot )
                leg.mToe = static_cast<i32>( j );
        if ( leg.mToe >= 0 )
            forward += PlaceOf( joints[static_cast<size_t>( leg.mToe )].mRest ) - at;
    }
    forward.y = 0;
    if ( glm::length( forward ) > 1e-4f )
        body.mForward = glm::normalize( forward );

    if ( head.empty() )
        return body;
    // Down from the head to the joint the legs hang from too, not taken: it
    // would turn them.
    vector<bool> legged( joints.size(), false );
    for ( size_t j = joints.size(); j-- > 0; )
    {
        const string name = Lowered( joints[j].mName );
        if ( name.find( "leg" ) != string::npos or name.find( "thigh" ) != string::npos or
             name.find( "foot" ) != string::npos )
            legged[j] = true;
        if ( legged[j] and joints[j].mParent >= 0 )
            legged[static_cast<size_t>( joints[j].mParent )] = true;
    }
    constexpr size_t cMost = 5;
    for ( i32 joint = find( head ); joint >= 0 and body.mHead.size() < cMost; joint = parentOf( joint ) )
    {
        if ( legged[static_cast<size_t>( joint )] or ( parentOf( joint ) < 0 and not body.mHead.empty() ) )
            break;
        body.mHead.push_back( static_cast<u32>( joint ) );
    }
    return body;
}

void LeanBody( const Lean& lean, BodyFrame& frame, BodyState& state )
{
    const vec3 place = PlaceOf( frame.mWorld );
    if ( frame.mDt > 0 )
    {
        // How fast it goes, and how fast that has gone lately: the difference
        // is the hurry, felt over `time` rather than in one frame.
        const f32 time = max( lean.mTime, 0.01f );
        vec3 velocity = state.mPlaceMaybe ? ( place - *state.mPlaceMaybe ) / frame.mDt : vec3( 0.0f );
        velocity.y = 0;
        // Put somewhere else, not hurried there.
        constexpr f32 cTeleport = 60.0f;
        if ( glm::length( velocity ) > cTeleport )
            velocity = state.mVelocity;
        const vec3 hurry = ( velocity - state.mVelocity ) / time;
        state.mVelocity += ( velocity - state.mVelocity ) * Toward( 1.0f / time, frame.mDt );
        // As far as a body must to stay on its feet, up to the limit.
        vec3 wanted = hurry / cGravity * lean.mAmount;
        const f32 most = tan( clamp( lean.mLimit, 0.0f, 1.2f ) );
        if ( const f32 far = glm::length( wanted ); far > most )
            wanted *= most / far;
        state.mLean += ( wanted - state.mLean ) * Toward( 1.0f / time, frame.mDt );
    }
    const vec3 way = glm::inverse( mat3( frame.mWorld ) ) * state.mLean;
    const f32 far = glm::length( state.mLean );
    if ( far < 1e-4f or glm::length( way ) < 1e-6f )
        return;
    const vec3 up = glm::normalize( glm::inverse( mat3( frame.mWorld ) ) * cUp );
    const vec3 axis = glm::cross( up, glm::normalize( way ) );
    if ( glm::length( axis ) < 1e-4f )
        return;
    const mat4 turned = glm::mat4_cast( glm::angleAxis( atan( far ), glm::normalize( axis ) ) );
    for ( mat4& pose : frame.mPoses )
        pose = turned * pose;
}

void PlantFeet( const FootIk& ik,
                const BodyJoints& joints,
                span<const mat4> feet,
                BodyFooting footing,
                const FindGround& findGround,
                BodyFrame& frame,
                BodyState& state )
{
    const f32 dt = frame.mDt;
    const f32 ground = frame.mWorld[3].y;
    const mat3 toModel = glm::inverse( mat3( frame.mWorld ) );
    const vec3 up = glm::normalize( toModel * cUp );
    // Metres of the world in one of the model's.
    const f32 scale = 1.0f / max( glm::length( toModel * cUp ), 1e-6f );

    // A seam or a stair loses the ground for a step or two; a jump shows at
    // once.
    state.mAirborne = footing.mOnGround ? 0.0f : state.mAirborne + dt;
    const bool flying = not footing.mOnGround and ( state.mAirborne > 0.1f or footing.mRise > 1.0f );
    state.mStanding = flying ? 0.0f : state.mStanding + dt;
    state.mPlanted += ( ( flying ? 0.0f : 1.0f ) - state.mPlanted ) * Toward( flying ? 25.0f : 10.0f, dt );

    // Put up a stair in one step, the feet stay where they were in the world
    // and come after; walking up a slope they are where the slope is.
    if ( state.mPlaceMaybe and dt > 0 and state.mStanding > 0.15f )
        if ( const f32 rise = ground - state.mPlaceMaybe->y;
             abs( rise ) > 5.0f * dt and abs( rise ) <= ik.mReach * 1.5f )
        {
            for ( f32& under : state.mGround )
                under -= rise;
            state.mPelvis -= rise;
        }

    array<f32, 2> flat{};
    f32 pelvis = 0;
    bool any = false;
    for ( size_t side = 0; side < 2; ++side )
    {
        const BodyJoints::Leg& leg = joints.mLegs[side];
        if ( leg.mHip < 0 )
            continue;
        const vec3 foot = vec3( frame.mWorld * vec4( PlaceOf( feet[static_cast<size_t>( leg.mFoot )] ), 1.0f ) );
        // Lifted off the ground it is of no weight, and lies as it likes.
        flat[side] = 1.0f - glm::smoothstep( 0.03f, 0.2f, ( foot.y - ground ) - leg.mHeight * scale );
        f32 wanted = 0;
        vec3 normal = cUp;
        const f32 top = ground + ik.mReach;
        const f32 bottom = ground - ik.mReach;
        if ( const auto underMaybe = findGround( foot, top, bottom ) )
        {
            wanted = underMaybe->mHeight - ground;
            normal = underMaybe->mNormal;
            // The toes over a step the heel is not on: the foot is on the
            // step, for it cannot go through it.
            if ( leg.mToe >= 0 )
            {
                const vec3 toe = vec3( frame.mWorld * vec4( PlaceOf( feet[static_cast<size_t>( leg.mToe )] ), 1.0f ) );
                const auto aheadMaybe = findGround( toe, top, bottom );
                const f32 length = glm::length( vec2( toe.x - foot.x, toe.z - foot.z ) );
                if ( aheadMaybe and aheadMaybe->mHeight - underMaybe->mHeight > max( length, 0.05f ) )
                {
                    wanted = aheadMaybe->mHeight - ground;
                    normal = cUp;
                }
            }
        }
        // Steeper than a foot bends: as far as it does.
        constexpr f32 cSteepest = 0.7f;
        if ( const f32 lies = acos( clamp( normal.y, -1.0f, 1.0f ) ); lies > cSteepest )
            normal = glm::normalize(
                glm::slerp( quat( 1.0f, 0.0f, 0.0f, 0.0f ), Between( cUp, normal ), cSteepest / lies ) * cUp );
        const f32 share = Toward( 18.0f, dt );
        state.mGround[side] += ( wanted - state.mGround[side] ) * share;
        state.mNormals[side] = glm::normalize( glm::mix( state.mNormals[side], normal, share ) );
        // The body goes down for a foot that bears it, and up only with both.
        const f32 bears = state.mGround[side] * ( state.mGround[side] < 0 ? flat[side] : 1.0f );
        pelvis = any ? min( pelvis, bears ) : bears;
        any = true;
    }
    if ( not any )
        return;
    state.mPelvis += ( pelvis - state.mPelvis ) * Toward( 14.0f, dt );
    const f32 weight = clamp( ik.mWeight, 0.0f, 1.0f ) * state.mPlanted;
    if ( weight < 1e-3f )
        return;

    const mat4 lowered = glm::translate( mat4( 1.0f ), toModel * vec3( 0.0f, state.mPelvis * weight, 0.0f ) );
    for ( mat4& pose : frame.mPoses )
        pose = lowered * pose;
    for ( size_t side = 0; side < 2; ++side )
    {
        const BodyJoints::Leg& leg = joints.mLegs[side];
        if ( leg.mHip < 0 )
            continue;
        const vec3 now = PlaceOf( frame.mPoses[static_cast<size_t>( leg.mFoot )] );
        const vec3 set =
            PlaceOf( feet[static_cast<size_t>( leg.mFoot )] ) + toModel * vec3( 0.0f, state.mGround[side], 0.0f );
        ReachWithLimb( frame, leg, glm::mix( now, set, weight ), joints.mForward );
        const vec3 normal = glm::normalize( toModel * state.mNormals[side] );
        const quat laid = glm::slerp( quat( 1.0f, 0.0f, 0.0f, 0.0f ), Between( up, normal ), weight * flat[side] );
        Turn( frame, leg.mFoot, laid, PlaceOf( frame.mPoses[static_cast<size_t>( leg.mFoot )] ) );
    }
}

void LookAtPoint( const LookAt& look,
                  const BodyJoints& joints,
                  opt<vec3> pointMaybe,
                  BodyFrame& frame,
                  BodyState& state )
{
    if ( joints.mHead.empty() )
        return;
    const size_t head = joints.mHead.front();
    const vec3 side = glm::cross( cUp, joints.mForward );
    const auto angles = [&]( vec3 way ) {
        return pair<f32, f32>( atan2( glm::dot( way, side ), glm::dot( way, joints.mForward ) ),
                               asin( clamp( way.y, -1.0f, 1.0f ) ) );
    };
    const auto way = [&]( f32 yaw, f32 pitch ) {
        return ( joints.mForward * cos( yaw ) + side * sin( yaw ) ) * cos( pitch ) + cUp * sin( pitch );
    };

    f32 yaw = state.mYaw;
    f32 pitch = state.mPitch;
    bool sees = false;
    if ( pointMaybe )
    {
        const vec3 to =
            vec3( glm::inverse( frame.mWorld ) * vec4( *pointMaybe, 1.0f ) ) - PlaceOf( frame.mPoses[head] );
        if ( glm::length( to ) > 1e-3f )
        {
            const auto [toYaw, toPitch] = angles( glm::normalize( to ) );
            // A little past its limit it strains for it; behind its back it
            // lets it go.
            sees = abs( toYaw ) < look.mLimit + 0.5f;
            const f32 steep = min( look.mLimit, 0.8f );
            yaw = clamp( toYaw, -look.mLimit, look.mLimit );
            pitch = clamp( toPitch, -steep, steep );
        }
    }
    const f32 rate = 1.0f / max( look.mTime, 0.01f );
    // Looking at nothing before, it starts from what it now sees.
    const f32 share = state.mLooking < 0.01f ? 1.0f : Toward( rate, frame.mDt );
    if ( sees )
    {
        state.mYaw += ( yaw - state.mYaw ) * share;
        state.mPitch += ( pitch - state.mPitch ) * share;
    }
    state.mLooking += ( ( sees ? 1.0f : 0.0f ) - state.mLooking ) * Toward( rate, frame.mDt );
    const f32 weight = clamp( look.mWeight, 0.0f, 1.0f ) * state.mLooking;
    if ( weight < 1e-3f )
        return;

    // From where its clip has it looking to there, in the model's space: one
    // turn, shared out, comes to the same whole.
    const quat now = TurnOf( frame.mPoses[head] ) * glm::inverse( TurnOf( frame.mJoints[head].mRest ) );
    const quat turn = Between( glm::normalize( now * joints.mForward ), way( state.mYaw, state.mPitch ) );
    const size_t others = joints.mHead.size() - 1;
    const f32 body = others > 0 ? clamp( look.mBody, 0.0f, 1.0f ) : 0.0f;
    const quat still( 1.0f, 0.0f, 0.0f, 0.0f );
    for ( size_t at = joints.mHead.size(); at-- > 0; )
    {
        const f32 part = at == 0 ? 1.0f - body : body / static_cast<f32>( others );
        const u32 joint = joints.mHead[at];
        Turn( frame, static_cast<i32>( joint ), glm::slerp( still, turn, part * weight ),
              PlaceOf( frame.mPoses[joint] ) );
    }
}
}
