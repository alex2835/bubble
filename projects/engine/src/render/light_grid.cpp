#include "bubble/render/light_grid.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/types/algorithm.hpp"

namespace bubble
{
namespace
{
// From where to where a cell is, along one way.
struct Span
{
    f32 mFrom = 0;
    f32 mTo = 0;
};

// How far a point is from the nearest of it, squared.
f32 AwaySquared( const Span& span, f32 at )
{
    const f32 away = max( max( span.mFrom - at, at - span.mTo ), 0.0f );
    return away * away;
}

// The part of a slice between two of the picture's lines, whose points are
// `from` and `to` aside a meter from the eye.
Span Widened( f32 from, f32 to, const Span& slice )
{
    return Span{ min( from * slice.mFrom, from * slice.mTo ), max( to * slice.mFrom, to * slice.mTo ) };
}
}

u32 LightGrid::CellOf( vec2 place, f32 depth ) const
{
    const ivec2 tile = glm::clamp( ivec2( glm::floor( place * vec2( cTiles ) ) ), ivec2( 0 ), cTiles - 1 );
    const f32 slice = depth < 1.0f ? 0.0f : 1.0f + floor( log2( depth ) * mSlicesPerDoubling );
    return ( static_cast<u32>( min( slice, static_cast<f32>( cSlices - 1 ) ) ) * static_cast<u32>( cTiles.y ) +
             static_cast<u32>( tile.y ) ) *
               static_cast<u32>( cTiles.x ) +
           static_cast<u32>( tile.x );
}

bool LightGrid::Has( u32 cell, u32 light ) const
{
    return ( mBits[cell * mWords + light / 32] >> ( light % 32 ) & 1u ) != 0;
}

void MakeLightGrid( LightGrid& grid, span<const RenderLight> lights, const RenderCamera& camera, f32 aspect )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Render: light grid" );
    constexpr size_t columns = static_cast<size_t>( LightGrid::cTiles.x );
    constexpr size_t rows = static_cast<size_t>( LightGrid::cTiles.y );
    grid.mWords = static_cast<u32>( ( lights.size() + 31 ) / 32 );
    grid.mBits.assign( size_t{ LightGrid::cCells } * grid.mWords, 0u );

    // Depths go away from the eye here, so along the camera's -Z.
    const mat4 toCamera = glm::inverse( camera.mWorld );
    const auto placed = [&]( const RenderLight& light ) {
        const vec3 at = toCamera * vec4( light.mPosition, 1.0f );
        return vec3( at.x, at.y, -at.z );
    };
    f32 farthest = 2.0f;
    for ( const RenderLight& light : lights )
        if ( light.mKind != RenderLightKind::Directional )
            farthest = max( farthest, placed( light ).z + light.mRange );
    farthest = min( farthest, max( camera.mFar, 2.0f ) );
    grid.mSlicesPerDoubling = static_cast<f32>( LightGrid::cSlices - 1 ) / log2( farthest );

    // A slice: how deep it is, and its cells' columns and rows.
    struct Slice
    {
        Span mDeep;
        array<Span, columns> mAcross;
        array<Span, rows> mDown;
    };
    array<Slice, LightGrid::cSlices> slices;
    const f32 up = tan( camera.mFov * 0.5f );
    const vec2 half( up * aspect, up );
    const vec2 step = 2.0f * half / vec2( LightGrid::cTiles );
    for ( u32 at = 0; at < LightGrid::cSlices; ++at )
    {
        Slice& slice = slices[at];
        slice.mDeep = Span{ at == 0 ? 0.0f : exp2( static_cast<f32>( at - 1 ) / grid.mSlicesPerDoubling ),
                            exp2( static_cast<f32>( at ) / grid.mSlicesPerDoubling ) };
        for ( size_t x = 0; x < columns; ++x )
            slice.mAcross[x] = Widened( static_cast<f32>( x ) * step.x - half.x,
                                        static_cast<f32>( x + 1 ) * step.x - half.x, slice.mDeep );
        // The first row is the picture's top.
        for ( size_t y = 0; y < rows; ++y )
            slice.mDown[y] = Widened( half.y - static_cast<f32>( y + 1 ) * step.y,
                                      half.y - static_cast<f32>( y ) * step.y, slice.mDeep );
    }

    for ( size_t at = 0; at < lights.size(); ++at )
    {
        const RenderLight& light = lights[at];
        const size_t word = at / 32;
        const u32 bit = 1u << ( at % 32 );
        if ( light.mKind == RenderLightKind::Directional )
        {
            for ( size_t cell = 0; cell < LightGrid::cCells; ++cell )
                grid.mBits[cell * grid.mWords + word] |= bit;
            continue;
        }
        const vec3 from = placed( light );
        const vec3 turned = toCamera * vec4( light.mDirection, 0.0f );
        const vec3 along( turned.x, turned.y, -turned.z );
        // A wide one's is no cone to be out of.
        const bool cone = light.mOuterCos > 0.0f;
        const f32 outerSin = sqrt( max( 1.0f - light.mOuterCos * light.mOuterCos, 0.0f ) );
        // The least ball that has all of its light: a cone's is ahead of it,
        // the narrower the smaller.
        const f32 ahead = not cone                                   ? 0.0f
                          : light.mOuterCos * light.mOuterCos > 0.5f ? light.mRange * 0.5f / light.mOuterCos
                                                                     : light.mRange * light.mOuterCos;
        const vec3 middle = from + along * ahead;
        const f32 radius = not cone                                   ? light.mRange
                           : light.mOuterCos * light.mOuterCos > 0.5f ? ahead
                                                                      : light.mRange * outerSin;
        const f32 reach = radius * radius;
        for ( size_t slice = 0; slice < LightGrid::cSlices; ++slice )
        {
            const auto& [deep, across, down] = slices[slice];
            const f32 deepAway = AwaySquared( deep, middle.z );
            if ( deepAway > reach )
                continue;
            array<f32, columns> acrossAway;
            for ( size_t x = 0; x < columns; ++x )
                acrossAway[x] = AwaySquared( across[x], middle.x );
            for ( size_t y = 0; y < rows; ++y )
            {
                const f32 rowAway = deepAway + AwaySquared( down[y], middle.y );
                if ( rowAway > reach )
                    continue;
                for ( size_t x = 0; x < columns; ++x )
                {
                    if ( rowAway + acrossAway[x] > reach )
                        continue;
                    if ( cone )
                    {
                        // The ball around the cell, against the cone's side.
                        const vec3 low( across[x].mFrom, down[y].mFrom, deep.mFrom );
                        const vec3 high( across[x].mTo, down[y].mTo, deep.mTo );
                        const vec3 away = ( low + high ) * 0.5f - from;
                        const f32 ball = glm::length( high - low ) * 0.5f;
                        const f32 forward = glm::dot( away, along );
                        const f32 aside = sqrt( max( glm::dot( away, away ) - forward * forward, 0.0f ) );
                        if ( forward < -ball or aside * light.mOuterCos - forward * outerSin > ball )
                            continue;
                    }
                    grid.mBits[( ( slice * rows + y ) * columns + x ) * grid.mWords + word] |= bit;
                }
            }
        }
    }
}
}
