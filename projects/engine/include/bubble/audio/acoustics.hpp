#pragma once
// How a place sounds: a room's echo, walls a sound comes through, the way it
// has through the air. Asked of the physics by rays, or said by a zone.
#include "bubble/core/name.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/math.hpp"
#include "bubble/types/string.hpp"

namespace bubble
{
// What the air and the walls of a level do to its sounds. A world's first
// counts; in one with none a sound is as it was recorded, but in an
// echo_zone.
struct Acoustics
{
    // The echo of the place the listener is in, found by rays: 0 none.
    f32 mEcho = 1;
    // What the walls are of, where no zone says.
    Name mWalls = "concrete"_n;
    // How much a wall in the way takes of a sound: 0 nothing.
    f32 mMuffle = 1;
    // How much of its high a sound loses on its way: 0 nothing.
    f32 mAir = 1;
    // Meters a second; 0 and every sound is here at once.
    f32 mSpeedOfSound = 343;
};

// A box that sounds as it says, whatever the rays find: a room, about its
// entity, turned and scaled with it. A smaller one within it has its own way.
struct EchoZone
{
    vec3 mSize{ 8.0f, 3.0f, 8.0f };
    Name mWalls = "concrete"_n;
    // Until the echo has died; 0 is as long as such a room's does.
    f32 mSeconds = 0;
    f32 mLevel = 1;
    // How far outside the box, in meters, nothing is left of it.
    f32 mFade = 1;
};

// How a place answers.
struct RoomSound
{
    f32 mSeconds = 0;
    // What share of that the high of it lasts.
    f32 mBright = 0.5f;
    // From wall to wall, on the average.
    f32 mMeters = 4;
    f32 mLevel = 0;

    friend bool operator==( const RoomSound&, const RoomSound& ) = default;
};

// What a wall is of.
struct WallSound
{
    // The share of a sound it keeps, and what share of an echo's length the
    // high of it lasts.
    f32 mTakes = 0.1f;
    f32 mBright = 0.5f;
};

// concrete, metal, wood, plaster, furnished, soft, cave - or what names
// there are.
expected<WallSound, string> TryWallSound( Name walls );
// "concrete,metal,...", for a field's choices.
extern const char* const cWallNames;

// A closed room's, by Sabine: the larger the longer, the softer the shorter.
RoomSound SoundOfRoom( vec3 size, const WallSound& walls );
// Of a place seen by rays going every way alike from a point: how far each
// went, less than 0 for one that met nothing. A street is less of a room, a
// field none.
RoomSound SoundOfPlace( span<const f32> ways, const WallSound& walls );
// `share` of the way from one to the other.
RoomSound Between( const RoomSound& from, const RoomSound& to, f32 share );
}
