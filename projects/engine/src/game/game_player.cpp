#include "bubble/game/game_player.hpp"
#include "bubble/audio/audio.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/core/utf8.hpp"
#include "bubble/data/png.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/renderer.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/stream.hpp"
#include "bubble/types/thread.hpp"
#include "bubble/ui/ui.hpp"
#include "bubble/world/game.hpp"

namespace bubble
{
expected<bool, string> TryTakePlayOption( PlayOptions& options, int argc, const char* const* argv, int& at )
{
    const string_view argument( argv[at] );
    if ( ( argument != "--frames" and argument != "--screenshot" ) or at + 1 >= argc )
        return false;
    const string_view value( argv[++at] );
    if ( argument == "--screenshot" )
    {
        options.mScreenshot = value;
        return true;
    }
    u64 frames = 0;
    const auto [end, error] = from_chars( value.data(), value.data() + value.size(), frames );
    if ( error != errc() or end != value.data() + value.size() )
        return unexpected( format( "--frames {}: a whole number of frames", value ) );
    options.mFramesMaybe = frames;
    return true;
}

expected<Scope<GamePlayer>, string> GamePlayer::TryStart( App& app,
                                                          AssetRegistry& assets,
                                                          Platform& platform,
                                                          AudioDevice& audio,
                                                          LevelLoader levels,
                                                          GamePlayerOptions options )
{
    auto sceneMaybe = levels.TryLoad( options.mLevel );
    if ( not sceneMaybe )
        return unexpected( std::move( sceneMaybe.error() ) );
    auto windowMaybe =
        platform.TryOpenWindow( WindowOptions{ .mTitle = options.mTitle, .mSize = options.mSize, .mResizable = true } );
    if ( not windowMaybe )
        return unexpected( std::move( windowMaybe.error() ) );
    const AssetId level = options.mLevel;
    Scope<GamePlayer> player( new GamePlayer( app, assets, platform, audio, std::move( levels ), std::move( options ),
                                              std::move( *windowMaybe ) ) );
    player->MakeWorld( std::move( *sceneMaybe ), level );
    return player;
}

GamePlayer::GamePlayer( App& app,
                        AssetRegistry& assets,
                        Platform& platform,
                        AudioDevice& audio,
                        LevelLoader levels,
                        GamePlayerOptions options,
                        Window window )
    : mApp( app ),
      mAssets( assets ),
      mPlatform( platform ),
      mAudio( audio ),
      mLevels( std::move( levels ) ),
      mWindow( std::move( window ) ),
      mInput( std::move( options.mActions ) ),
      mStartup( Gpu::Start( mWindow ) ),
      mView( CreateScope<RenderView>() )
{
}

GamePlayer::~GamePlayer() = default;

void GamePlayer::MakeWorld( Scene scene, const AssetId& levelId )
{
    // The world before goes first: the new one's sounds and scripts are the
    // only ones.
    mWorld.reset();
    mWorld = CreateScope<World>( mApp, std::move( scene ), WorldOptions{ .mLevel = levelId } );
    mWorld->SetInput( WorldInput{ .mLatchStep = [this] { return mInput.LatchStep(); },
                                  .mLatchFrame = [this] { return mInput.LatchFrame(); } } );
    // Its scripts are told what the window is.
    mWorld->Get<Game>().SetFullscreen( mFullscreen );
}

void GamePlayer::TakeInput()
{
    UiWorld& ui = mWorld->Get<UiWorld>();
    // The UI's screen is the window, in the units of its pointer.
    ui.SetScreen( mWindow.Size() );
    for ( const InputEvent& event : mPlatform.Poll() )
    {
        // A browser plays sound once the page saw a gesture.
        mAudio.Resume();
        // The cursor held for a camera, hidden: its pointer presses nothing
        // of the UI.
        const bool held = mWorld->Get<Game>().CursorLocked() and
                          ( holds_alternative<MouseMove>( event ) or holds_alternative<MouseDown>( event ) or
                            holds_alternative<MouseUp>( event ) );
        // What the UI takes the game does not see.
        if ( not held and ui.Take( event ) )
            continue;
        mInput.Handle( event );
    }
}

void GamePlayer::ServeGame()
{
    // A world a level: another's when a script asks for it, its scripts
    // started anew.
    if ( const auto levelIdMaybe = mWorld->Get<Game>().TakeLevelAsked() )
    {
        if ( auto levelMaybe = mLevels.TryLoad( *levelIdMaybe ) )
            MakeWorld( std::move( *levelMaybe ), *levelIdMaybe );
        else
            LogError( "game.load_level: {}", levelMaybe.error() );
    }
    if ( const bool fullscreen = mWorld->Get<Game>().FullscreenAsked().value_or( false ); fullscreen != mFullscreen )
    {
        mFullscreen = fullscreen;
        mWindow.SetFullscreen( fullscreen );
    }
    if ( const bool locked = mWorld->Get<Game>().CursorLocked(); locked != mCursorLocked )
    {
        mCursorLocked = locked;
        mWindow.SetCursorLocked( locked );
    }
}

bool GamePlayer::GpuReady()
{
    if ( mGpu )
        return true;
    auto finishedMaybe = mStartup->TryFinish();
    if ( not finishedMaybe )
        return false;
    if ( not *finishedMaybe )
    {
        mError = std::move( finishedMaybe->error() );
        return false;
    }
    mGpu = std::move( **finishedMaybe );
    mRenderer = CreateScope<Renderer>( *mGpu, mAssets );
    return true;
}

void GamePlayer::Draw()
{
    GpuSurface& surface = *mGpu->TrySurface();
    surface.Resize( mWindow.PixelSize() );
    const RenderScene& scene = mWorld->Get<RenderScene>();
    // Presenting waits for the display, which paces the loop.
    if ( not scene.mCameras.empty() )
        if ( auto viewMaybe = surface.TryAcquire() )
        {
            mRenderer->Draw(
                *mView, scene, scene.mCameras.front(),
                RenderTarget{ .mView = viewMaybe->Get(), .mSize = surface.Size(), .mFormat = surface.ViewFormat() },
                mWorld->Get<UiScene>() );
            surface.Present();
            ++mFramesDrawn;
            return;
        }
    // No camera to see through: a frame all the same, to whoever counts.
    if ( scene.mCameras.empty() )
        ++mFramesDrawn;
#ifndef __EMSCRIPTEN__
    // Nothing presented - minimized, no camera -, nothing to wait for.
    this_thread::sleep_for( chrono::milliseconds( 10 ) );
#endif
}

bool GamePlayer::Frame( f64 elapsed )
{
    BUBBLE_PROFILE_ZONE();
    TakeInput();
    mWorld->Frame( elapsed );
    mApp.GetJobs().RunMainQueue();
    ServeGame();
    if ( GpuReady() )
    {
        mGpu->Poll();
        Draw();
    }
    return mError.empty() and not mPlatform.QuitRequested() and not mWorld->Get<Game>().QuitAsked();
}

expected<void, string> GamePlayer::TryPlay( const PlayOptions& options, function<void( f64 elapsed )> beforeFrame )
{
    mPlatform.Run( [&]( f64 elapsed ) {
        if ( beforeFrame )
            beforeFrame( elapsed );
        return Frame( elapsed ) and not( options.mFramesMaybe and mFramesDrawn >= *options.mFramesMaybe );
    } );
    if ( not mError.empty() )
        return unexpected( mError );
    if ( options.mScreenshot.empty() )
        return {};
    const auto pictureMaybe = TryScreenshot();
    if ( not pictureMaybe )
        return unexpected( format( "screenshot: {}", pictureMaybe.error() ) );
    ofstream( PathFromUtf8( options.mScreenshot ), ios::binary ) << *pictureMaybe;
    LogInfo( "{} written", options.mScreenshot );
    return {};
}

expected<string, string> GamePlayer::TryScreenshot()
{
    const RenderScene& scene = mWorld->Get<RenderScene>();
    if ( not mRenderer or scene.mCameras.empty() )
        return unexpected( "nothing is drawn yet"s );
    // The same frame again, into a texture that can be read back.
    const GpuTexture shot( *mGpu,
                           GpuTextureOptions{ .mSize = mWindow.PixelSize(),
                                              .mMips = 1,
                                              .mFormat = WGPUTextureFormat_RGBA8UnormSrgb,
                                              .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc,
                                              .mLabel = "screenshot" } );
    mRenderer->Draw( *mView, scene, scene.mCameras.front(),
                     RenderTarget{ .mView = shot.View(), .mSize = shot.Size(), .mFormat = shot.Format() },
                     mWorld->Get<UiScene>() );
    auto pixelsMaybe = mGpu->TryReadRgba8( shot );
    if ( not pixelsMaybe )
        return unexpected( std::move( pixelsMaybe.error() ) );
    return EncodePng( *pixelsMaybe, shot.Size() );
}
}
