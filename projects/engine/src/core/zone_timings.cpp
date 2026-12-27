#include "bubble/core/zone_timings.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/opt_ref.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
namespace
{
// Whose the thread's zones are: the profiler's own state.
OptRef<ZoneTimings>& Current()
{
    thread_local OptRef<ZoneTimings> sCurrentMaybe;
    return sCurrentMaybe;
}

f64 Milliseconds( chrono::steady_clock::duration time )
{
    return chrono::duration<f64, std::milli>( time ).count();
}
}

ZoneTimings::ZoneTimings()
{
    if ( Current() )
        throw logic_error( "ZoneTimings: this thread's zones are added up already" );
    Current() = *this;
    ZoneTimer::sTiming = true;
}

ZoneTimings::~ZoneTimings()
{
    ZoneTimer::sTiming = false;
    Current() = nullopt;
}

void ZoneTimings::Enter( string_view name )
{
    const auto& inside = mZones[mCurrent].mInside;
    const auto found = ranges::find( inside, name, [&]( u32 zone ) { return string_view( mZones[zone].mName ); } );
    if ( found != inside.end() )
    {
        mCurrent = *found;
        return;
    }
    const u32 made = static_cast<u32>( mZones.size() );
    mZones[mCurrent].mInside.push_back( made );
    mZones.push_back( Zone{ .mName = string( name ), .mParent = mCurrent, .mInside = {} } );
    mCurrent = made;
}

void ZoneTimings::Leave( Clock::duration time )
{
    Zone& zone = mZones[mCurrent];
    zone.mTime += time;
    ++zone.mTimes;
    mCurrent = zone.mParent;
}

void ZoneTimings::EndFrame()
{
    const Clock::time_point now = Clock::now();
    mFrames.push_back( Milliseconds( now - mFrameBegan ) );
    mFrameBegan = now;
}

string ZoneTimings::Describe() const
{
    if ( mFrames.empty() )
        return "no frame timed";
    vector<f64> frames = mFrames;
    ranges::sort( frames );
    f64 sum = 0;
    for ( const f64 frame : frames )
        sum += frame;
    const f64 mean = sum / static_cast<f64>( frames.size() );
    string text = format( "{} frames: {:.2f} ms a frame, {:.0f} a second; median {:.2f}, one in twenty over {:.2f}",
                          frames.size(), mean, 1000.0 / max( mean, 1e-6 ), frames[frames.size() / 2],
                          frames[frames.size() * 19 / 20] );
    text += format( "\n  {:<40}{:>9}{:>9}{:>11}", "", "ms/frame", "times", "ms each" );
    Describe( text, 0, 0 );
    return text;
}

void ZoneTimings::Describe( string& text, u32 zone, u32 depth ) const
{
    vector<u32> inside = mZones[zone].mInside;
    ranges::sort( inside, {}, [&]( u32 at ) { return -mZones[at].mTime; } );
    const f64 frames = static_cast<f64>( mFrames.size() );
    for ( const u32 at : inside )
    {
        const Zone& one = mZones[at];
        const string name = string( depth * 2, ' ' ) + one.mName;
        const f64 time = Milliseconds( one.mTime );
        text +=
            format( "\n  {:<40}{:>9.3f}{:>9.2f}{:>11.3f}", name, time / frames, static_cast<f64>( one.mTimes ) / frames,
                    time / static_cast<f64>( max( one.mTimes, u64{ 1 } ) ) );
        Describe( text, at, depth + 1 );
    }
}

void ZoneTimer::Begin( string_view name )
{
    Current()->Enter( name );
    mBegan = ZoneTimings::Clock::now();
}

void ZoneTimer::End()
{
    // Whoever added up may have gone inside the zone.
    if ( const auto currentMaybe = Current() )
        currentMaybe->Leave( ZoneTimings::Clock::now() - mBegan );
}
}
