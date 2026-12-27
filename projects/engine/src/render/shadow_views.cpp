#include "bubble/render/shadow_views.hpp"
#include "bubble/types/algorithm.hpp"
#include <glm/ext/matrix_clip_space.hpp>

namespace bubble
{
namespace
{
// Slices nearer than this are not worth a cascade of their own.
constexpr f32 cNearest = 0.5f;
// Between slices alike (0) and each as many times the one before (1), which
// gives every slice the same detail on screen but the nearest too much.
constexpr f32 cLogarithmic = 0.8f;

struct Ball
{
    // How far down the camera's axis.
    f32 mCentre = 0;
    f32 mRadius = 0;
};

// The smallest ball around the camera's view between two distances; the
// slope is that of the view's corners, per meter ahead.
Ball BallAround( f32 near, f32 far, f32 cornerSlope )
{
    const f32 slope2 = cornerSlope * cornerSlope;
    // Wide enough, the far end alone decides.
    if ( slope2 >= ( far - near ) / ( far + near ) )
        return Ball{ .mCentre = far, .mRadius = far * cornerSlope };
    const f32 centre = 0.5f * ( far + near ) * ( 1.0f + slope2 );
    return Ball{ .mCentre = centre, .mRadius = sqrt( ( far - centre ) * ( far - centre ) + far * far * slope2 ) };
}

// From a lamp along `direction` out to its range, `slope` meters aside a
// meter ahead.
ShadowView LampView( const RenderLight& light, vec3 direction, f32 slope, u32 mapSize )
{
    // Texels past the edge, for the lookups around one there and the offset
    // along the normal.
    const f32 wide = slope * ( 1.0f + 8.0f / static_cast<f32>( mapSize ) );
    const vec3 up = abs( direction.y ) > 0.99f ? vec3( 0.0f, 0.0f, 1.0f ) : vec3( 0.0f, 1.0f, 0.0f );
    const f32 range = max( light.mRange, 0.01f );
    // Reversed as the camera's: near and far swapped.
    return ShadowView{ .mViewProjection =
                           glm::perspectiveRH_ZO( 2.0f * atan( wide ), 1.0f, range, min( 0.05f, range * 0.1f ) ) *
                           glm::lookAtRH( light.mPosition, light.mPosition + direction, up ),
                       .mTexel = 2.0f * wide / static_cast<f32>( mapSize ) };
}
}

vector<ShadowView> CascadesOf( vec3 direction,
                               const RenderCamera& camera,
                               f32 aspect,
                               f32 distance,
                               vec3 boundsMin,
                               vec3 boundsMax,
                               u32 count,
                               u32 mapSize )
{
    const vec3 eye( camera.mWorld[3] );
    const vec3 ahead = glm::normalize( -vec3( camera.mWorld[2] ) );
    const f32 cornerSlope = tan( camera.mFov * 0.5f ) * sqrt( 1.0f + aspect * aspect );
    const f32 last = max( min( distance, camera.mFar ), cNearest * 2.0f );

    // The light's own axes, about the world's origin: what views are placed
    // by stays put while the camera moves. Looking straight up or down, Y is
    // no up.
    const vec3 up = abs( direction.y ) > 0.99f ? vec3( 0.0f, 0.0f, 1.0f ) : vec3( 0.0f, 1.0f, 0.0f );
    const mat4 toLight = glm::lookAtRH( vec3( 0.0f ), direction, up );
    // From the scene's nearest point to the light to its farthest: one
    // depth for every view, so none ends within another.
    f32 nearest = numeric_limits<f32>::max();
    f32 farthest = -numeric_limits<f32>::max();
    for ( u32 corner = 0; corner < 8; ++corner )
    {
        const vec3 point( corner & 1 ? boundsMax.x : boundsMin.x, corner & 2 ? boundsMax.y : boundsMin.y,
                          corner & 4 ? boundsMax.z : boundsMin.z );
        nearest = min( nearest, glm::dot( point, direction ) );
        farthest = max( farthest, glm::dot( point, direction ) );
    }

    vector<ShadowView> views;
    f32 from = 0.0f;
    for ( u32 slice = 1; slice <= count; ++slice )
    {
        const f32 share = static_cast<f32>( slice ) / static_cast<f32>( count );
        const f32 to =
            glm::mix( cNearest + ( last - cNearest ) * share, cNearest * pow( last / cNearest, share ), cLogarithmic );
        const Ball ball = BallAround( from, to, cornerSlope );
        const f32 texel = ball.mRadius * 2.0f / static_cast<f32>( mapSize );
        const vec3 centre = vec3( toLight * vec4( eye + ahead * ball.mCentre, 1.0f ) );
        const vec2 snapped = glm::round( vec2( centre ) / texel ) * texel;
        // A margin: what lies on the nearest plane itself is drawn.
        views.push_back(
            ShadowView{ .mViewProjection = glm::orthoRH_ZO( snapped.x - ball.mRadius, snapped.x + ball.mRadius,
                                                            snapped.y - ball.mRadius, snapped.y + ball.mRadius,
                                                            farthest + 1.0f, nearest - 1.0f ) *
                                           toLight,
                        .mTexel = texel } );
        from = to;
    }
    return views;
}

ShadowView SpotShadowView( const RenderLight& light, u32 mapSize )
{
    // Wider than 80° to a side, a flat map holds no cone.
    const f32 cosine = max( light.mOuterCos, 0.17f );
    return LampView( light, light.mDirection, sqrt( 1.0f - cosine * cosine ) / cosine, mapSize );
}

array<ShadowView, 6> PointShadowViews( const RenderLight& light, u32 mapSize )
{
    array<ShadowView, 6> views;
    for ( u32 face = 0; face < 6; ++face )
    {
        vec3 direction( 0.0f );
        direction[static_cast<i32>( face / 2 )] = face % 2 == 0 ? 1.0f : -1.0f;
        views[face] = LampView( light, direction, 1.0f, mapSize );
    }
    return views;
}

pair<vec3, vec3> LampBounds( const RenderLight& light )
{
    vec3 low = light.mPosition;
    vec3 high = light.mPosition;
    const f32 half =
        light.mKind == RenderLightKind::Spot ? acos( glm::clamp( light.mOuterCos, -1.0f, 1.0f ) ) : glm::pi<f32>();
    for ( i32 axis = 0; axis < 3; ++axis )
    {
        // The way in the cone that goes farthest along the axis, and back.
        const f32 along = acos( glm::clamp( light.mDirection[axis], -1.0f, 1.0f ) );
        const auto farthest = [&]( f32 angle ) { return light.mRange * max( cos( max( angle - half, 0.0f ) ), 0.0f ); };
        high[axis] += farthest( along );
        low[axis] -= farthest( glm::pi<f32>() - along );
    }
    return { low, high };
}

bool LampReaches( const RenderLight& light, vec3 boundsMin, vec3 boundsMax )
{
    const vec3 nearest = glm::clamp( light.mPosition, boundsMin, boundsMax ) - light.mPosition;
    if ( glm::dot( nearest, nearest ) >= light.mRange * light.mRange )
        return false;
    if ( light.mKind != RenderLightKind::Spot or light.mOuterCos <= 0.0f )
        return true;
    // The sphere around the box, by how far it is from the cone's side.
    const vec3 centre = ( boundsMin + boundsMax ) * 0.5f - light.mPosition;
    const f32 radius = glm::length( boundsMax - boundsMin ) * 0.5f;
    const f32 along = glm::dot( centre, light.mDirection );
    const f32 across = sqrt( max( glm::dot( centre, centre ) - along * along, 0.0f ) );
    const f32 sine = sqrt( 1.0f - light.mOuterCos * light.mOuterCos );
    return light.mOuterCos * across - sine * along <= radius;
}
}
