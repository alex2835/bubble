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
};
static_assert( sizeof( FogData ) == 32 );
static_assert( offsetof( FogData, mHeight ) == 16 );

inline FogData ToFogData( const opt<Fog>& fogMaybe )
{
    if ( not fogMaybe )
        return FogData{};
    return FogData{ .mColor = vec3( ToLinear( fogMaybe->mColor ) ),
                    .mDensity = glm::max( fogMaybe->mDensity, 0.0f ),
                    .mHeight = fogMaybe->mHeight,
                    .mFalloff = glm::max( fogMaybe->mFalloff, 0.0f ),
                    .mStart = glm::max( fogMaybe->mStart, 0.0f ),
                    .mSky = glm::clamp( fogMaybe->mSky, 0.0f, 1.0f ) };
}
}
