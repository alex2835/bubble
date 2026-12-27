#pragma once
// What stands around the listener, felt by rays a few at a time: how large
// the place is, and where a sound behind a wall finds its way out.
#include "bubble/audio/acoustics.hpp"
#include "bubble/physics/physics.hpp"
#include "bubble/scene/scene.hpp"

namespace bubble
{
// How a sound gets from its place to the ears.
struct SoundWay
{
    // What is left of it, less for its distance, and up to what pitch.
    f32 mGain = 1;
    f32 mCutoff = 20000;
    // Where it is heard from: a doorway, for one in the next room, as far as
    // it went.
    vec3 mFrom{ 0.0f };
};

class Surroundings
{
public:
    // Where the ears are now. The first time, and after a jump, all of the
    // rays at once; else a few of them.
    void Feel( PhysicsWorld& physics, vec3 ears );
    // Nothing is known of what is around.
    void Forget() { mFelt = false; }

    RoomSound Place( const WallSound& walls ) const { return SoundOfPlace( mWays, walls ); }
    // From `at`, a sound of `source` - or of nobody -. As much of what is in
    // the way as `muffle` says.
    SoundWay WayTo( PhysicsWorld& physics, const Scene& scene, vec3 at, Entity source, f32 muffle ) const;

private:
    void FeelAround( PhysicsWorld& physics, u32 ray );
    void FeelLevel( PhysicsWorld& physics, u32 ray );

    // All around alike, for how large the place is; less than 0 met nothing.
    static constexpr u32 cAround = 64;
    // On the level of the ears, for the doorways.
    static constexpr u32 cLevel = 96;
    vec3 mEars{ 0.0f };
    vector<f32> mWays = vector<f32>( cAround, -1.0f );
    vector<f32> mLevelWays = vector<f32>( cLevel, 0.0f );
    vector<vec3> mLevelEars = vector<vec3>( cLevel, vec3( 0.0f ) );
    u32 mNext = 0;
    bool mFelt = false;
};
}
