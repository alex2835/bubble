#include "bubble/core/profile.hpp"
#include "bubble/core/zone_timings.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/utility.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
i64 Fibonacci( i64 n )
{
    BUBBLE_PROFILE_ZONE();
    return n < 2 ? n : Fibonacci( n - 1 ) + Fibonacci( n - 2 );
}
}

// The macros compile and leave the code's meaning alone with the profiler
// on and off; with it on and no profiler connected nothing is recorded.
TEST_CASE( "Profiler zones do not change what the code does" )
{
    BUBBLE_PROFILE_THREAD_NAME( "tests" );
    i64 result = 0;
    {
        BUBBLE_PROFILE_ZONE_NAMED( "fibonacci" );
        result = Fibonacci( 15 );
    }
    BUBBLE_PROFILE_PLOT( "fibonacci", result );
    BUBBLE_PROFILE_FRAME();
    CHECK( result == 610 );
}

// The web has one thread.
#ifndef __EMSCRIPTEN__
TEST_CASE( "Zones added up are a tree, each under the one it runs in, by the frame" )
{
    const auto inner = [] {
        BUBBLE_PROFILE_ZONE_NAMED( "inner" );
        this_thread::sleep_for( chrono::milliseconds( 2 ) );
    };
    // Before anyone adds up it is no one's.
    inner();
    ZoneTimings timings;
    CHECK( timings.Describe() == "no frame timed" );
    CHECK_THROWS_WITH_AS( ZoneTimings(), "ZoneTimings: this thread's zones are added up already", logic_error );
    for ( u32 frame = 0; frame < 2; ++frame )
    {
        {
            BUBBLE_PROFILE_ZONE_NAMED( "outer" );
            inner();
            inner();
        }
        // Another thread's are not this one's.
        thread( inner ).join();
        timings.EndFrame();
    }
    const string text = timings.Describe();
    CAPTURE( text );
    CHECK( text.starts_with( "2 frames: " ) );
    const size_t outer = text.find( "\n  outer  " );
    const size_t under = text.find( "\n    inner  " );
    CHECK( outer != string::npos );
    CHECK( under != string::npos );
    CHECK( outer < under );
    CHECK( text.find( " 1.00 ", outer ) < under );
    CHECK( text.find( " 2.00 ", under ) != string::npos );
    // No zone of its own at the top.
    CHECK( text.find( "\n  inner" ) == string::npos );
}
#endif
