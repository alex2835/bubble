#pragma once
#include "bubble/assets/asset_registry.hpp"
#include "bubble/game/level_loader.hpp"
#include "bubble/game/play_options.hpp"
#include "bubble/game/player_settings.hpp"
#include "bubble/input/input.hpp"
#include "bubble/platform/platform.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/types/function.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
class AudioDevice;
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
    // The player's, the App's module's own (AddEngineModules): given the
    // actions above, read from the file, applied and kept there.
    Ref<PlayerSettings> mSettings = CreateRef<PlayerSettings>();
    // Empty for none kept.
    OsPath mSettingsFile;
    // The App's network module's own; none for a game nobody joins.
    Ref<NetworkSession> mNetwork;
};

// A game being played in a window of its own: a world a level, input to its
// UI and its actions, the picture of its first camera, what its scripts ask
// of the Game service - the cursor, another level, to quit -, the player's settings in effect. What bubble_game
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
    // seconds first. On the web it returns at once, the game going on after:
    // the player outlives main there, and an error is shown on the page.
    expected<void, string> TryPlay( const PlayOptions& options, function<void( f64 elapsed )> beforeFrame = {} );

    // `elapsed` seconds of it, and its picture. False once it is over: quit,
    // its window closed, or what it cannot go on without failed - Error
    // says.
    bool Frame( f64 elapsed );

    const string& Error() const { return mError; }
    // Pictures shown so far.
    u64 FramesDrawn() const { return mFramesDrawn; }
#ifndef __EMSCRIPTEN__
    // The last frame's picture as a PNG. Not on the web: it waits for the
    // GPU.
    expected<string, string> TryScreenshot();
#endif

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
    // The settings applied when they changed, and written once they have
    // been still for a while.
    void ServeSettings( f64 elapsed );
    void ApplySettings();
    void SaveSettings();
    // Whether there is a GPU to draw with yet.
    bool GpuReady();
    void Draw();
    void WarmNext();
    // A level just made: its picture drawn where no one looks until all of
    // it has loaded. True while it is waited for.
    bool Loading( f64 elapsed );

    App& mApp;
    AssetRegistry& mAssets;
    Platform& mPlatform;
    AudioDevice& mAudio;
    LevelLoader mLevels;
    Window mWindow;
    Input mInput;
    Ref<PlayerSettings> mSettings;
    OsPath mSettingsFile;
    Ref<NetworkSession> mNetwork;
    // The changes of the settings applied, and how long ago the last ones
    // not written came.
    u64 mChangesApplied = 0;
    opt<f64> mUnsavedForMaybe;
    // The GPU after the window, and gone before it.
    Scope<GpuStartup> mStartup;
    Scope<Gpu> mGpu;
    Scope<Renderer> mRenderer;
    Scope<RenderView> mView;
    // The renderer to come, when the settings ask for one made anew: drawing
    // where no one looks until its materials are built, the one before still
    // on the screen, or a frame would show them all white.
    struct Next;
    // How long the level has been loading, the picture before it still on
    // the screen and its time standing still; nothing once it is shown.
    opt<f64> mLoadingForMaybe;
    // Frames of it in a row with nothing more to load.
    u32 mSettledFrames = 0;
    // The GPU still at what those frames drew: its pipelines, in a browser.
    opt<GpuFence> mDrawnMaybe;
    Scope<Next> mNext;
    Scope<World> mWorld;
    string mError;
    u64 mFramesDrawn = 0;
    bool mCursorLocked = false;
    bool mFullscreen = false;
    // Frames as fast as they come, whatever the settings say.
    bool mUnpaced = false;
};
}
