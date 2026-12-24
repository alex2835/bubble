#pragma once
#include "bubble/assets/asset_registry.hpp"
#include "bubble/game/level_loader.hpp"
#include "bubble/input/input.hpp"
#include "bubble/platform/platform.hpp"
#include "bubble/types/function.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
class AudioDevice;
class Gpu;
class GpuStartup;
class Renderer;
class RenderView;

struct GamePlayerOptions
{
    // The window's.
    string mTitle;
    ivec2 mSize{ 1280, 720 };
    ActionMap mActions;
    // The level it starts with.
    AssetId mLevel;
};

// How long a game plays when it is not for a player: a build checked, a
// picture taken.
struct PlayOptions
{
    // Quits after so many frames.
    opt<u64> mFramesMaybe;
    // The last of them written here as a PNG; empty, none.
    string mScreenshot;
};

// --frames N and --screenshot file.png, as every program that plays a game
// takes them: whether the argument at `at` is one, moved past its value; the
// error when the value is wrong.
expected<bool, string> TryTakePlayOption( PlayOptions& options, int argc, const char* const* argv, int& at );

// A game being played in a window of its own: a world a level, input to its
// UI and its actions, the picture of its first camera, what its scripts ask
// of the Game service - the cursor, another level, to quit. What bubble_game
// and bubble_runner are around.
class GamePlayer
{
public:
    // All outlive it; `audio` is what the App's module plays through.
    static expected<Scope<GamePlayer>, string> TryStart( App& app,
                                                         AssetRegistry& assets,
                                                         Platform& platform,
                                                         AudioDevice& audio,
                                                         LevelLoader levels,
                                                         GamePlayerOptions options );
    ~GamePlayer();
    GamePlayer( const GamePlayer& ) = delete;
    GamePlayer& operator=( const GamePlayer& ) = delete;

    // The whole of it, on the platform's frames, until it is over; what it
    // could not go on without is the error. `beforeFrame` hears each frame's
    // seconds first. On the web it does not return.
    expected<void, string> TryPlay( const PlayOptions& options, function<void( f64 elapsed )> beforeFrame = {} );

    // `elapsed` seconds of it, and its picture. False once it is over: quit,
    // its window closed, or what it cannot go on without failed - Error
    // says.
    bool Frame( f64 elapsed );

    const string& Error() const { return mError; }
    // Pictures shown so far.
    u64 FramesDrawn() const { return mFramesDrawn; }
    // The last frame's picture as a PNG.
    expected<string, string> TryScreenshot();

private:
    GamePlayer( App& app,
                AssetRegistry& assets,
                Platform& platform,
                AudioDevice& audio,
                LevelLoader levels,
                GamePlayerOptions options,
                Window window );

    void MakeWorld( Scene scene, const AssetId& levelId );
    void TakeInput();
    void ServeGame();
    // Whether there is a GPU to draw with yet.
    bool GpuReady();
    void Draw();

    App& mApp;
    AssetRegistry& mAssets;
    Platform& mPlatform;
    AudioDevice& mAudio;
    LevelLoader mLevels;
    Window mWindow;
    Input mInput;
    // The GPU after the window, and gone before it.
    Scope<GpuStartup> mStartup;
    Scope<Gpu> mGpu;
    Scope<Renderer> mRenderer;
    Scope<RenderView> mView;
    Scope<World> mWorld;
    string mError;
    u64 mFramesDrawn = 0;
    bool mCursorLocked = false;
    bool mFullscreen = false;
};
}
