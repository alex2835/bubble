#include "bubble/render/water.hpp"
#include "bubble/scene/scene.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"

namespace bubble
{
namespace
{
// Seconds a ring is seen.
constexpr f32 cRingLife = 3.5f;

f32 Faintness( const RenderWaterRing& ring )
{
    return ring.mStrength * ( 1.0f - ring.mAge / cRingLife );
}
}

opt<f32> WaterPlace::TryHeight( vec3 point ) const
{
    if ( mUp.y < 1e-3f )
        return nullopt;
    const vec3 from = point - mMiddle;
    const f32 height = mMiddle.y - ( mUp.x * from.x + mUp.z * from.z ) / mUp.y;
    const vec3 place( mFromWorld * vec4( point.x, height, point.z, 1.0f ) );
    if ( abs( place.x ) > mHalfSize.x or abs( place.z ) > mHalfSize.y )
        return nullopt;
    return height;
}

vector<WaterPlace> WatersOf( const Scene& scene )
{
    vector<WaterPlace> waters;
    for ( const Entity entity : scene.EntitiesWith<Water>() )
    {
        const Water& water = scene.Get<Water>( entity );
        const mat4 world = ComputeWorldMatrix( scene, entity );
        const vec3 up = glm::cross( vec3( world[2] ), vec3( world[0] ) );
        // Flattened to nothing it has no surface.
        if ( glm::length( up ) < 1e-6f or abs( glm::determinant( world ) ) < 1e-9f )
            continue;
        waters.push_back( WaterPlace{ .mEntity = entity,
                                      .mFromWorld = glm::inverse( world ),
                                      .mMiddle = vec3( world[3] ),
                                      .mUp = glm::normalize( up ),
                                      .mHalfSize = vec2( water.mWidth, water.mLength ) * 0.5f } );
    }
    return waters;
}

opt<WaterSurface> TrySurfaceAt( span<const WaterPlace> waters, vec3 point )
{
    opt<WaterSurface> foundMaybe;
    for ( const WaterPlace& water : waters )
    {
        const auto heightMaybe = water.TryHeight( point );
        if ( not heightMaybe )
            continue;
        const bool over = *heightMaybe >= point.y;
        const bool foundOver = foundMaybe and foundMaybe->mHeight >= point.y;
        if ( not foundMaybe or ( over and not foundOver ) or
             ( over == foundOver and abs( *heightMaybe - point.y ) < abs( foundMaybe->mHeight - point.y ) ) )
            foundMaybe = WaterSurface{ .mEntity = water.mEntity, .mHeight = *heightMaybe, .mUp = water.mUp };
    }
    return foundMaybe;
}

void WaterRings::Add( vec3 at, f32 strength )
{
    if ( not( strength > 0.0f ) or not isfinite( at.x ) or not isfinite( at.y ) or not isfinite( at.z ) )
        return;
    const RenderWaterRing ring{ .mPlace = at, .mAge = 0, .mStrength = min( strength, 4.0f ) };
    if ( mRings.size() < cMost )
    {
        mRings.push_back( ring );
        return;
    }
    const auto faintest = ranges::min_element( mRings, {}, Faintness );
    if ( Faintness( *faintest ) < Faintness( ring ) )
        *faintest = ring;
}

void WaterRings::Advance( f32 dt, RenderScene& scene )
{
    for ( RenderWaterRing& ring : mRings )
        ring.mAge += dt;
    erase_if( mRings, []( const RenderWaterRing& ring ) { return ring.mAge >= cRingLife; } );
    scene.mWaterRings = mRings;
}
}
