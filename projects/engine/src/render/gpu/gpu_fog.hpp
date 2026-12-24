#pragma once
#include "bubble/render/render_scene.hpp"

namespace bubble
{
// fog.wgsl's Fog, in the uniforms of what is seen through it.
struct alignas( 16 ) FogData
{
    vec3 mColor{ 0.0f };
    f32 mDensity = 0;
    f32 mHeight = 0;
    f32 mFalloff = 0;
    f32 mStart = 0;
    f32 mSky = 0;
    vec3 mToSun{ 0.0f, 1.0f, 0.0f };
    f32 mFromSky = 0;
    vec3 mGlow{ 0.0f };
    f32 mVolume = 0;
};
static_assert( sizeof( FogData ) == 64 );
static_assert( offsetof( FogData, mGlow ) == 48 );
static_assert( offsetof( FogData, mHeight ) == 16 );

// `sunMaybe`: the light it glows with.
inline FogData ToFogData( const opt<Fog>& fogMaybe, OptRef<const RenderLight> sunMaybe )
{
    if ( not fogMaybe )
        return FogData{};
    FogData data{ .mColor = vec3( ToLinear( fogMaybe->mColor ) ),
                  .mDensity = glm::max( fogMaybe->mDensity, 0.0f ),
                  .mHeight = fogMaybe->mHeight,
                  .mFalloff = glm::max( fogMaybe->mFalloff, 0.0f ),
                  .mStart = glm::max( fogMaybe->mStart, 0.0f ),
                  .mSky = glm::clamp( fogMaybe->mSky, 0.0f, 1.0f ),
                  .mFromSky = glm::clamp( fogMaybe->mFromSky, 0.0f, 1.0f ) };
    if ( sunMaybe )
    {
        data.mToSun = -sunMaybe->mDirection;
        data.mGlow = sunMaybe->mRadiance * glm::max( fogMaybe->mSunGlow, 0.0f );
    }
    return data;
}
}
