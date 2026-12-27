#pragma once
// Profiler zones. With BUBBLE_PROFILE on they go to Tracy - run the Tracy
// profiler (same version as deps/tracy) and connect; without it the zones can
// still be added up in the program (ZoneTimings, bubble_runner --timings), and
// the other macros are nothing at all. Modules use these, never Tracy directly.
//
//   void World::Frame()
//   {
//       BUBBLE_PROFILE_ZONE();                    // named after the function
//       { BUBBLE_PROFILE_ZONE_NAMED( "physics" ); ... }
//       { BUBBLE_PROFILE_ZONE_TEXT( path ); ... }  // named as it runs
//       BUBBLE_PROFILE_PLOT( "draw calls", n );
//       BUBBLE_PROFILE_FRAME();                   // once per frame
//   }

#include "bubble/core/zone_timings.hpp"

#define BUBBLE_ZONE_JOINED( a, b ) a##b
#define BUBBLE_ZONE_VARIABLE( line ) BUBBLE_ZONE_JOINED( bubbleZone, line )
#define BUBBLE_ZONE_TIMER( name ) const ::bubble::ZoneTimer BUBBLE_ZONE_VARIABLE( __LINE__ )( name )

#ifdef BUBBLE_PROFILE_ENABLED

#include <tracy/Tracy.hpp>

#define BUBBLE_PROFILE_ZONE()                                                                                          \
    ZoneScoped;                                                                                                        \
    BUBBLE_ZONE_TIMER( __func__ )
#define BUBBLE_PROFILE_ZONE_NAMED( name )                                                                              \
    ZoneScopedN( name );                                                                                               \
    BUBBLE_ZONE_TIMER( name )
#define BUBBLE_PROFILE_ZONE_TEXT( text )                                                                               \
    ZoneScoped;                                                                                                        \
    ZoneName( ( text ).data(), ( text ).size() );                                                                      \
    BUBBLE_ZONE_TIMER( text )
#define BUBBLE_PROFILE_FRAME() FrameMark
#define BUBBLE_PROFILE_PLOT( name, value ) TracyPlot( name, value )
// A line on the timeline; `text` is copied.
#define BUBBLE_PROFILE_MESSAGE( text, size ) TracyMessage( text, size )
#define BUBBLE_PROFILE_THREAD_NAME( name ) tracy::SetThreadName( name )

#else

#define BUBBLE_PROFILE_ZONE() BUBBLE_ZONE_TIMER( __func__ )
#define BUBBLE_PROFILE_ZONE_NAMED( name ) BUBBLE_ZONE_TIMER( name )
#define BUBBLE_PROFILE_ZONE_TEXT( text ) BUBBLE_ZONE_TIMER( text )
#define BUBBLE_PROFILE_FRAME() static_cast<void>( 0 )
#define BUBBLE_PROFILE_PLOT( name, value ) static_cast<void>( 0 )
#define BUBBLE_PROFILE_MESSAGE( text, size ) static_cast<void>( 0 )
#define BUBBLE_PROFILE_THREAD_NAME( name ) static_cast<void>( 0 )

#endif
