#include "pose_rate.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/matrix.hpp"

namespace bubble
{
namespace
{
// A share of the picture's height a body takes, and the poses a second enough
// for one no larger.
struct PoseRate
{
    f32 mShare = 0;
    f32 mPerSecond = 0;
};
constexpr array<PoseRate, 3> cRates{ { { 0.05f, 12.0f }, { 0.1f, 20.0f }, { 0.2f, 30.0f } } };
// Out of sight, near or far.
constexpr f32 cUnseenPerSecond = 10.0f;

struct Sight
{
    f32 mShare = 0;
    bool mSeen = false;
};

Sight SightOf( const RenderEye& eye, vec3 center, f32 radius )
{
    const vec3 at( glm::inverse( eye.mCamera.mWorld ) * vec4( center, 1.0f ) );
    const f32 ahead = -at.z;
    const f32 tall = tan( eye.mCamera.mFov * 0.5f );
    const f32 wide = tall * eye.mAspect;
    // Twice its ball: a camera that turns finds it posed.
    const f32 margin = radius * 2.0f;
    const bool seen = ahead > -margin and ahead < eye.mCamera.mFar + margin and
                      abs( at.y ) < max( ahead, 0.0f ) * tall + margin * sqrt( 1.0f + tall * tall ) and
                      abs( at.x ) < max( ahead, 0.0f ) * wide + margin * sqrt( 1.0f + wide * wide );
    return Sight{ .mShare = radius / max( glm::length( at ) * tall, 1e-4f ), .mSeen = seen };
}
}

f32 PoseInterval( span<const RenderEye> eyes, vec3 center, f32 radius )
{
    if ( eyes.empty() )
        return 0;
    f32 perSecond = 0;
    for ( const RenderEye& eye : eyes )
    {
        const Sight sight = SightOf( eye, center, radius );
        const auto rate = ranges::find_if( cRates, [&]( const PoseRate& step ) { return sight.mShare < step.mShare; } );
        if ( sight.mSeen and rate == cRates.end() )
            return 0;
        const f32 wanted = rate == cRates.end() ? cUnseenPerSecond : rate->mPerSecond;
        perSecond = max( perSecond, sight.mSeen ? wanted : min( wanted, cUnseenPerSecond ) );
    }
    return 1.0f / perSecond;
}
}
