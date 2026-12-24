#include "bubble/render/atmosphere.hpp"
#include "bubble/types/algorithm.hpp"
#include <glm/common.hpp>
#include <glm/exponential.hpp>

namespace bubble
{
namespace
{
// Kept in step with atmosphere.wgsl. Kilometers.
constexpr f32 cGround = 6360.0f;
constexpr f32 cTop = 6460.0f;

vec3 ExtinctionAt( f32 height, f32 haze )
{
    const f32 dust = exp( -height / 1.2f ) * max( haze, 0.0f );
    return vec3( 0.005802f, 0.013558f, 0.0331f ) * exp( -height / 8.0f ) + ( 0.003996f + 0.000444f ) * dust +
           vec3( 0.00065f, 0.001881f, 0.000085f ) * max( 1.0f - abs( height - 25.0f ) / 15.0f, 0.0f );
}

// Along a ray from the ground out of the air.
vec3 Through( f32 up, f32 haze )
{
    const f32 b = cGround * up;
    const f32 distance = -b + sqrt( b * b + cTop * cTop - cGround * cGround );
    constexpr u32 cSteps = 64;
    vec3 depth( 0.0f );
    f32 before = 0;
    for ( u32 step = 0; step < cSteps; ++step )
    {
        // Closer together near the ground, where the air is the thickest.
        const f32 share = static_cast<f32>( step + 1 ) / static_cast<f32>( cSteps );
        const f32 after = distance * share * share;
        const f32 along = ( before + after ) * 0.5f;
        const f32 radius = sqrt( cGround * cGround + along * along + 2.0f * b * along );
        depth += ExtinctionAt( max( radius - cGround, 0.0f ), haze ) * ( after - before );
        before = after;
    }
    return glm::exp( -depth );
}
}

vec3 SunThroughAir( f32 up, f32 haze )
{
    // The sun is half a degree across: it sets by and by.
    constexpr f32 cHalfSun = 0.005f;
    const f32 seen = glm::smoothstep( -cHalfSun, cHalfSun, up );
    if ( seen <= 0.0f )
        return vec3( 0.0f );
    return Through( max( up, 0.0f ), haze ) * SunAboveAir( haze ) * seen;
}

vec3 SunAboveAir( f32 haze )
{
    return 1.0f / Through( 1.0f, haze );
}

f32 DuskGain( f32 up )
{
    constexpr f32 cMost = 16.0f;
    // From just before the sun touches the horizon to 5 degrees under it.
    return pow( cMost, glm::smoothstep( -0.03f, 0.09f, -up ) );
}
}
