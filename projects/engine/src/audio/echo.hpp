#pragma once
// What a room answers to a sound with: an echo's sound worked out sample by
// sample, on the audio thread, from nothing but how long it lasts, how bright
// it is, how large the room is and how loud. Known to no one but audio_nodes.
#include "bubble/types/containers.hpp"
#include "bubble/types/number.hpp"

namespace bubble
{
// How a room sounds.
struct EchoSound
{
    // Until it is a thousandth as loud.
    f32 mSeconds = 0;
    // What share of that the high of it lasts.
    f32 mBright = 0.5f;
    // From wall to wall, on the average: when its answers come.
    f32 mMeters = 4;
    // The echo's whole energy against the sound's own, as a volume.
    f32 mLevel = 0;
};

// One room's echo. Its first answers are a few taps, a step of the room
// apart; the rest is eight delays feeding each other through a matrix that
// loses nothing, each losing what the room's walls take on the way.
class EchoTank
{
public:
    explicit EchoTank( u32 sampleRate );

    // The room, from silence on.
    void Begin( const EchoSound& sound );
    void Clear();
    // The same room answering longer or shorter: it goes on.
    void Last( const EchoSound& sound );
    // Adds its answer to `in` to `out`; both interleaved stereo.
    void Add( span<const f32> in, span<f32> out );
    // Nothing of it is left to hear.
    bool Quiet() const { return mPeak < 1e-5f; }

private:
    static constexpr u32 cLines = 8;
    static constexpr u32 cTaps = 6;
    static constexpr u32 cDiffusers = 3;

    // Samples on a ring as long as a power of two.
    struct Ring
    {
        vector<f32> mSamples;
        u32 mMask = 0;

        void Fit( u32 longest );
        void Clear();
        f32 Back( u32 now, u32 samples ) const { return mSamples[( now - samples ) & mMask]; }
        void Put( u32 now, f32 sample ) { mSamples[now & mMask] = sample; }
    };
    struct Line
    {
        Ring mRing;
        u32 mLength = 1;
        // Kept at each pass, and how much of the high of it is not.
        f32 mKeep = 0;
        f32 mDull = 0;
        f32 mHeld = 0;
    };
    struct Diffuser
    {
        Ring mRing;
        u32 mLength = 1;
    };

    f32 mRate;
    u32 mNow = 0;
    // The sound itself on its way to the walls, by ear.
    Ring mBefore[2];
    u32 mWait = 0;
    u32 mTaps[cTaps]{};
    Diffuser mDiffusers[2][cDiffusers];
    Line mLines[cLines];
    f32 mLoud = 0;
    f32 mTurn = 0;
    // Under what a room answers to at all.
    f32 mLow[2]{};
    f32 mPeak = 0;
};

// The echo where the listener is. Another room gets a tank of its own, and
// the last one's dies away as it would have.
class Echo
{
public:
    explicit Echo( u32 sampleRate );

    // Fills `out` with the answer to `in`; both interleaved stereo.
    void Answer( const EchoSound& sound, span<const f32> in, span<f32> out );
    // Nothing was ever heard here: another level.
    void Forget();

private:
    f32 mRate;
    EchoTank mTanks[2];
    // How loud each hears what is played now, going to what it should be.
    f32 mHears[2]{};
    u32 mActive = 0;
    // From wall to wall in the active one; 0 before the first.
    f32 mMeters = 0;
    vector<f32> mFed;
};
}
