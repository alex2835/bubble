#pragma once
// What stands in the mix between a voice and the ears, as miniaudio's nodes:
// a voice's own - its distance, a wall in its way -, the room's echo, and
// ears deafened by a blast. The game's thread sets what they should be, the
// audio's goes there smoothly.
#include "bubble/types/pointer.hpp"
#include "bubble/types/thread.hpp"
#include "echo.hpp"
#include <miniaudio.h>

namespace bubble
{
// A low-pass whose cutoff can move while it plays, in as many channels as
// there are, the first eight told apart.
class LowPass
{
public:
    // Hertz; from cOpen on it lets everything by, untouched.
    void Set( f32 cutoff, f32 rate );
    void Run( f32* frames, u32 count, u32 channels );
    static constexpr f32 cOpen = 19000.0f;

private:
    static constexpr u32 cChannels = 8;
    f32 mG = 0;
    f32 mDivided = 1;
    f32 mFirst[cChannels]{};
    f32 mSecond[cChannels]{};
    bool mOpen = true;
};

// One in, two out: to its bus, and to the room.
struct VoiceNode
{
    // First: miniaudio's pointer to a node is one to this.
    ma_node_base mBase{};
    atomic<f32> mWantedGain{ 1 };
    atomic<f32> mWantedEcho{ 0 };
    atomic<f32> mWantedCutoff{ LowPass::cOpen };

    // The audio thread's own.
    f32 mRate = 0;
    u32 mChannels = 0;
    f32 mGain = 0;
    f32 mEcho = 0;
    f32 mCutoff = LowPass::cOpen;
    bool mBegun = false;
    LowPass mLowPass;

    bool TryInit( ma_node_graph& graph, u32 channels, f32 rate );
    // What it goes to; its first sound has it at once.
    void Set( f32 gain, f32 echo, f32 cutoff );
};

struct EchoNode
{
    ma_node_base mBase{};
    // The room; an EchoSound's.
    atomic<f32> mSeconds{ 0 };
    atomic<f32> mBright{ 0.5f };
    atomic<f32> mMeters{ 4 };
    atomic<f32> mLevel{ 0 };
    // How many times it was told to forget what it heard.
    atomic<u32> mForgets{ 0 };

    u32 mForgot = 0;
    u32 mChannels = 0;
    Scope<Echo> mEcho;
    vector<f32> mIn;
    vector<f32> mOut;

    bool TryInit( ma_node_graph& graph, u32 channels, u32 rate );
    void Set( const EchoSound& sound );
};

struct DeafNode
{
    ma_node_base mBase{};
    // 0 hears all, 1 next to nothing but the ringing.
    atomic<f32> mWanted{ 0 };
    atomic<f32> mRings{ 0 };

    f32 mRate = 0;
    u32 mChannels = 0;
    f32 mDeaf = 0;
    f32 mRinging = 0;
    f32 mTurn = 0;
    LowPass mLowPass;

    bool TryInit( ma_node_graph& graph, u32 channels, f32 rate );
};
}
