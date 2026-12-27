#include "bubble/audio/acoustics.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/matrix.hpp"

namespace bubble
{
namespace
{
struct NamedWall
{
    string_view mName;
    WallSound mSound;
};

constexpr NamedWall cWalls[] = {
    { "concrete", { .mTakes = 0.11f, .mBright = 0.55f } }, { "metal", { .mTakes = 0.08f, .mBright = 0.85f } },
    { "wood", { .mTakes = 0.16f, .mBright = 0.45f } },     { "plaster", { .mTakes = 0.14f, .mBright = 0.6f } },
    { "furnished", { .mTakes = 0.3f, .mBright = 0.4f } },  { "soft", { .mTakes = 0.55f, .mBright = 0.25f } },
    { "cave", { .mTakes = 0.09f, .mBright = 0.3f } },
};

constexpr f32 cShortestEcho = 0.12f;
constexpr f32 cLongestEcho = 8.0f;
// And of the way itself, each meter.
constexpr f32 cAirTakes = 0.002f;
// The whole echo half as loud as the sound itself: a room is heard, and what
// is said in it still understood.
constexpr f32 cRoomLevel = 0.5f;

// Sabine's, by the way from wall to wall, which is four volumes over the
// surface.
f32 SecondsOf( f32 meters, f32 takes )
{
    return clamp( 0.0403f * meters / ( takes + cAirTakes * meters ), cShortestEcho, cLongestEcho );
}
}

const char* const cWallNames = "concrete,metal,wood,plaster,furnished,soft,cave";

expected<WallSound, string> TryWallSound( Name walls )
{
    const string name = walls.ToString();
    for ( const NamedWall& wall : cWalls )
        if ( wall.mName == name )
            return wall.mSound;
    string names;
    for ( const NamedWall& wall : cWalls )
        names += ( names.empty() ? "" : ", " ) + string( wall.mName );
    return unexpected( format( "walls: {} is not one of {}", name, names ) );
}

RoomSound SoundOfRoom( vec3 size, const WallSound& walls )
{
    const vec3 sides = glm::max( glm::abs( size ), vec3( 0.1f ) );
    const f32 volume = sides.x * sides.y * sides.z;
    const f32 surface = 2.0f * ( sides.x * sides.y + sides.y * sides.z + sides.z * sides.x );
    const f32 meters = 4.0f * volume / surface;
    return RoomSound{
        .mSeconds = SecondsOf( meters, walls.mTakes ), .mBright = walls.mBright, .mMeters = meters, .mLevel = cRoomLevel
    };
}

RoomSound SoundOfPlace( span<const f32> ways, const WallSound& walls )
{
    f32 sum = 0;
    u32 met = 0;
    for ( const f32 way : ways )
        if ( way >= 0.0f )
        {
            sum += way;
            ++met;
        }
    if ( met == 0 )
        return {};
    const f32 closed = static_cast<f32>( met ) / static_cast<f32>( ways.size() );
    const f32 meters = sum / static_cast<f32>( met ) * 4.0f / 3.0f;
    // The ground is half of all there is around, and answers with nothing.
    // Of what is over it, a few walls are little of a room.
    const f32 walled = clamp( ( closed - 0.55f ) / 0.4f, 0.0f, 1.0f );
    // What goes out through an opening does not come back.
    const f32 takes = walls.mTakes * closed + ( 1.0f - closed );
    return RoomSound{ .mSeconds = SecondsOf( meters, takes ),
                      .mBright = walls.mBright,
                      .mMeters = meters,
                      .mLevel = cRoomLevel * walled };
}

RoomSound Between( const RoomSound& from, const RoomSound& to, f32 share )
{
    // One that is not heard at all has no say in what the other is.
    if ( from.mLevel <= 0.0f )
        return RoomSound{
            .mSeconds = to.mSeconds, .mBright = to.mBright, .mMeters = to.mMeters, .mLevel = to.mLevel * share
        };
    if ( to.mLevel <= 0.0f )
        return RoomSound{ .mSeconds = from.mSeconds,
                          .mBright = from.mBright,
                          .mMeters = from.mMeters,
                          .mLevel = from.mLevel * ( 1.0f - share ) };
    return RoomSound{ .mSeconds = glm::mix( from.mSeconds, to.mSeconds, share ),
                      .mBright = glm::mix( from.mBright, to.mBright, share ),
                      .mMeters = glm::mix( from.mMeters, to.mMeters, share ),
                      .mLevel = glm::mix( from.mLevel, to.mLevel, share ) };
}
}
