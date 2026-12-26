#include "bubble/core/process.hpp"
#include <csignal>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

namespace bubble
{
namespace
{
// A signal's handler has nothing else to tell with.
volatile std::sig_atomic_t sStopAsked = 0;
}

void WatchForStop()
{
    const auto stop = []( int ) { sStopAsked = 1; };
    std::signal( SIGINT, stop );
    std::signal( SIGTERM, stop );
}

bool StopAsked()
{
    return sStopAsked != 0;
}

void InitProcess()
{
#ifdef _WIN32
    SetConsoleOutputCP( CP_UTF8 );
    SetConsoleCP( CP_UTF8 );
#endif
}

bool ProcessUsesUtf8()
{
#ifdef _WIN32
    return GetACP() == CP_UTF8;
#else
    return true;
#endif
}
}
