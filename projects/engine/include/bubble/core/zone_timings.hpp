#pragma once
// The profiler's zones added up in the program itself: what a frame's time
// goes to, as text, with no profiler connected. bubble_runner's --timings.
#include "bubble/types/containers.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/thread.hpp"

namespace bubble
{
// Adds up the zones (BUBBLE_PROFILE_ZONE) of the thread it is made on while
// it lives, each under the one it runs in: a wait for the pool counts, the
// pool's own work does not. One a thread at a time.
class ZoneTimings
{
public:
    ZoneTimings();
    ~ZoneTimings();
    ZoneTimings( const ZoneTimings& ) = delete;
    ZoneTimings& operator=( const ZoneTimings& ) = delete;

    // Between two frames, outside every zone: what came since the last call
    // was a frame.
    void EndFrame();
    // The frames' milliseconds - mean, median, the slowest twentieth -, then
    // the zones as a tree: milliseconds a frame, how many times a frame -
    // fewer than one for a world's step at many frames a second -, and
    // milliseconds each time.
    string Describe() const;

private:
    friend class ZoneTimer;
    using Clock = chrono::steady_clock;

    struct Zone
    {
        string_view mName;
        u32 mParent = 0;
        vector<u32> mInside;
        Clock::duration mTime{};
        u64 mTimes = 0;
    };

    void Enter( string_view name );
    void Leave( Clock::duration time );
    void Describe( string& text, u32 zone, u32 depth ) const;

    // The first is the frame itself.
    vector<Zone> mZones{ Zone() };
    u32 mCurrent = 0;
    Clock::time_point mFrameBegan = Clock::now();
    vector<f64> mFrames;
};

// A zone: what the macros of profile.hpp put in a scope. Next to nothing while
// no one adds up. `name` outlives everything, as a literal does.
class ZoneTimer
{
public:
    explicit ZoneTimer( string_view name ) : mTimed( sTiming )
    {
        if ( mTimed )
            Begin( name );
    }
    ~ZoneTimer()
    {
        if ( mTimed )
            End();
    }
    ZoneTimer( const ZoneTimer& ) = delete;
    ZoneTimer& operator=( const ZoneTimer& ) = delete;

private:
    friend class ZoneTimings;

    void Begin( string_view name );
    void End();

    // Whether this thread's zones are added up.
    static inline thread_local constinit bool sTiming = false;

    bool mTimed = false;
    ZoneTimings::Clock::time_point mBegan;
};
}
