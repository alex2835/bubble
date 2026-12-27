#include "surroundings.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/matrix.hpp"

namespace bubble
{
namespace
{
// As far as a ray looks: a wall farther off is no room's.
constexpr f32 cFar = 60.0f;
// Of the rays all around and of those on the level, a frame.
constexpr u32 cAroundAFrame = 4;
constexpr u32 cLevelAFrame = 8;
// The ears moved so far in a frame were put there.
constexpr f32 cJump = 4.0f;
// What lies this near a sound's place is what makes it: a wall that is hit,
// the box that fell.
constexpr f32 cOwn = 0.35f;
// How far past an edge one looks behind it.
constexpr f32 cPast = 0.35f;
constexpr f32 cClear = 20000.0f;

// The way of the ray, all of them spread alike over a ball.
vec3 Around( u32 ray, u32 of )
{
    const f32 up = 1.0f - 2.0f * ( static_cast<f32>( ray ) + 0.5f ) / static_cast<f32>( of );
    const f32 turn = static_cast<f32>( ray ) * 2.39996323f;
    const f32 out = sqrt( 1.0f - up * up );
    return vec3( cos( turn ) * out, up, sin( turn ) * out );
}

vec3 Level( u32 ray, u32 of )
{
    const f32 turn = 2.0f * glm::pi<f32>() * static_cast<f32>( ray ) / static_cast<f32>( of );
    return vec3( cos( turn ), 0.0f, sin( turn ) );
}

bool OneOf( const Scene& scene, Entity hit, Entity source )
{
    // Under a body that moves it is a part of it, an engine in its car; under
    // a wall it is only sorted there.
    return source != Entity::Null and ( hit == source or IsAncestor( scene, source, hit ) or
                                        ( scene.Has<RigidBody>( hit ) and IsAncestor( scene, hit, source ) ) );
}
}

void Surroundings::FeelAround( PhysicsWorld& physics, u32 ray )
{
    const auto hitMaybe = physics.TryRaycast( mEars, mEars + Around( ray, cAround ) * cFar );
    mWays[ray] = hitMaybe ? hitMaybe->mDistance : -1.0f;
}

void Surroundings::FeelLevel( PhysicsWorld& physics, u32 ray )
{
    const auto hitMaybe = physics.TryRaycast( mEars, mEars + Level( ray, cLevel ) * cFar );
    mLevelWays[ray] = hitMaybe ? hitMaybe->mDistance : cFar;
    mLevelEars[ray] = mEars;
}

void Surroundings::Feel( PhysicsWorld& physics, vec3 ears )
{
    const bool all = not mFelt or glm::length( ears - mEars ) > cJump;
    mEars = ears;
    mFelt = true;
    if ( all )
    {
        for ( u32 ray = 0; ray < cAround; ++ray )
            FeelAround( physics, ray );
        for ( u32 ray = 0; ray < cLevel; ++ray )
            FeelLevel( physics, ray );
        return;
    }
    ++mNext;
    // Far from each other, one after another: a turn of the head's worth of
    // them is not old all at once.
    for ( u32 ray = 0; ray < cAroundAFrame; ++ray )
        FeelAround( physics, ( mNext + ray * cAround / cAroundAFrame ) % cAround );
    for ( u32 ray = 0; ray < cLevelAFrame; ++ray )
        FeelLevel( physics, ( mNext + ray * cLevel / cLevelAFrame ) % cLevel );
}

SoundWay Surroundings::WayTo( PhysicsWorld& physics, const Scene& scene, vec3 at, Entity source, f32 muffle ) const
{
    const SoundWay clear{ .mGain = 1, .mCutoff = cClear, .mFrom = at };
    const vec3 way = at - mEars;
    const f32 meters = glm::length( way );
    if ( muffle <= 0.0f or meters < cOwn )
        return clear;
    const auto stands = [&]( vec3 from, vec3 to ) -> opt<RayHit> {
        auto hitMaybe = physics.TryRaycast( from, to );
        if ( not hitMaybe or glm::length( hitMaybe->mPoint - at ) < cOwn or OneOf( scene, hitMaybe->mEntity, source ) )
            return nullopt;
        return hitMaybe;
    };
    const auto wallMaybe = stands( mEars, at );
    if ( not wallMaybe )
        return clear;

    // Through it: as thick as from its near side to its far one, all that
    // stands between counted in.
    f32 thick = 0.3f;
    if ( const auto backMaybe = physics.TryRaycast( at, mEars ); backMaybe and backMaybe->mDistance > cOwn )
        thick = max( glm::length( backMaybe->mPoint - wallMaybe->mPoint ), 0.02f );
    SoundWay best{ .mGain = max( 0.45f * exp( -thick / 0.8f ), 0.03f ),
                   .mCutoff = max( 900.0f * exp( -thick / 1.5f ), 250.0f ),
                   .mFrom = at };

    // Round it: past an edge seen from here, from where the sound is seen.
    // The more it has to turn there, the less of it does.
    f32 loudest = best.mGain / meters;
    const auto round = [&]( vec3 edge ) {
        const vec3 first = edge - mEars;
        const vec3 second = at - edge;
        const f32 there = glm::length( first );
        const f32 on = glm::length( second );
        if ( there < 0.05f or on < 0.05f )
            return;
        const f32 turned = acos( clamp( glm::dot( first, second ) / ( there * on ), -1.0f, 1.0f ) ) / glm::pi<f32>();
        const f32 gain = max( 1.0f - 1.1f * turned, 0.2f );
        const f32 loud = gain / ( there + on );
        if ( loud <= loudest or stands( edge, at ) )
            return;
        loudest = loud;
        best = SoundWay{ .mGain = gain,
                         .mCutoff = cClear * pow( 0.06f, min( turned * 2.0f, 1.0f ) ),
                         .mFrom = mEars + first / there * ( there + on ) };
    };
    // Over a low one.
    const vec3 over = wallMaybe->mPoint + vec3( 0.0f, 1.3f, 0.0f );
    if ( not physics.TryRaycast( mEars, over ) )
        round( over );
    // By the edges on the level of the ears: where one ray goes much farther
    // than the next, there is a corner, or a side of a doorway.
    for ( u32 ray = 0; ray < cLevel; ++ray )
    {
        const u32 next = ( ray + 1 ) % cLevel;
        const bool longer = mLevelWays[next] > mLevelWays[ray];
        const f32 near = min( mLevelWays[ray], mLevelWays[next] );
        const f32 far = max( mLevelWays[ray], mLevelWays[next] );
        if ( far < near * 1.3f + cPast * 2.0f )
            continue;
        const u32 open = longer ? next : ray;
        round( mLevelEars[open] + Level( open, cLevel ) * ( near + cPast ) );
    }

    // Less of all that, when less is asked for.
    best.mGain = pow( best.mGain, muffle );
    best.mCutoff = cClear * pow( best.mCutoff / cClear, muffle );
    return best;
}
}
