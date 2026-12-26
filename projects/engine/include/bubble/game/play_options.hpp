#pragma once
#include "bubble/assets/asset_catalog.hpp"
#include "bubble/network/network_session.hpp"
#include "bubble/world/project.hpp"

namespace bubble
{
// How a game is started, by its command line, when it is not just by a
// player: a build checked, a picture taken, a game played together.
struct PlayOptions
{
    // Quits after so many frames; a server, that many sixtieths of a second.
    opt<u64> mFramesMaybe;
    // The last of them written here as a PNG; empty, none.
    string mScreenshot;
    // The profiler's zones added up, logged at the end: what a frame's time
    // goes to, the display not waited for.
    bool mTimings = false;
    // The level to start with, by its path; empty for the project's own.
    string mLevel;

    enum class Play : u8
    {
        // As the game's own menus say.
        Alone,
        // Others may join from the start.
        Host,
        // Others alone play: no window here (GameServer).
        Serve,
        // At the server of mAddress.
        Join,
    };
    Play mPlay = Play::Alone;
    string mAddress;
    // Of one that hosts or serves.
    ServerOptions mServer;

    // How long a server runs; none for ever.
    opt<f64> TrySeconds() const
    {
        return mFramesMaybe.transform( []( u64 frames ) { return static_cast<f64>( frames ) / 60.0; } );
    }
};

// --frames N, --screenshot file.png, --timings, --level path, --host,
// --server, --join address, and of a server --port N, --players N and --name
// text, as every program that plays a game takes them: whether the argument
// at `at` is one, moved past its value; the error when the value is wrong.
expected<bool, string> TryTakePlayOption( PlayOptions& options, int argc, const char* const* argv, int& at );

// The level the options name, or the project's start level.
expected<AssetId, string> TryLevelToPlay( const PlayOptions& options,
                                          const ProjectSettings& settings,
                                          const AssetCatalog& catalog );
}
