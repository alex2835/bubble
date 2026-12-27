#include "bubble/game/game_player.hpp"
#include "bubble/audio/audio.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/core/utf8.hpp"
#include "bubble/core/zone_timings.hpp"
#include "bubble/data/png.hpp"
#include "bubble/localization/language.hpp"
#include "bubble/render/gpu/renderer.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/stream.hpp"
#include "bubble/types/thread.hpp"
#include "bubble/ui/ui.hpp"
#include "bubble/world/game.hpp"

namespace bubble
{
namespace
{
// How finely a picture is drawn, as the player chose: high is what the
// renderer does by itself.
RendererOptions OptionsOf( const PlayerSettings& settings )
{
    RendererOptions options;
    options.mSamples = settings.Flag( "antialiasing" ) ? options.mSamples : 1;
    options.mAmbientOcclusion = settings.Flag( "ambient_occlusion" );
    options.mLightShafts = settings.Flag( "light_shafts" );
    const string& grass = settings.Choice( "grass" );
    options.mGrass = grass == "low" ? 0.3f : grass == "medium" ? 0.6f : 1.0f;
    const string& shadows = settings.Choice( "shadows" );
    if ( shadows == "off" )
        options.mShadowCascades = options.mSpotShadows = options.mPointShadows = 0;
    else if ( shadows == "low" )
    {
        options.mShadowMapSize = 1024;
        options.mShadowCascades = 2;
        options.mSpotShadows = 8;
        options.mSpotShadowMapSize = 512;
        options.mPointShadows = 2;
        options.mPointShadowMapSize = 256;
    }
    else if ( shadows == "medium" )
    {
        options.mShadowCascades = 3;
        options.mSpotShadows = 16;
        options.mSpotShadowMapSize = 512;
        options.mPointShadows = 4;
    }
    return options;
}
}

namespace
{
// The world drawn for what the drawing loads and compiles, into a texture
// thrown away: true while anything in it is on its way still.
bool DrawUnseen( Gpu& gpu, Renderer& renderer, RenderView& view, World& world )
{
    const GpuTexture target( gpu, GpuTextureOptions{ .mSize = ivec2( 64, 36 ),
                                                     .mMips = 1,
                                                     .mFormat = gpu.TrySurface()->ViewFormat(),
                                                     .mUsage = WGPUTextureUsage_RenderAttachment,
                                                     .mLabel = "unseen" } );
    const RenderScene& scene = world.Get<RenderScene>();
    view.SetPreload( true );
    renderer.Draw( view, scene, scene.mCameras.front(),
                   RenderTarget{ .mView = target.View(), .mSize = target.Size(), .mFormat = target.Format() },
                   world.Get<UiScene>() );
    view.SetPreload( false );
    return view.Stats().mLoading > 0;
}
}

struct GamePlayer::Next
{
    // A material that never comes does not keep the player waiting.
    static constexpr u32 cMostFrames = 60;

    Next( Gpu& gpu, AssetRegistry& assets, const RendererOptions& options )
        : mRenderer( CreateScope<Renderer>( gpu, assets, options ) ),
          mView( CreateScope<RenderView>() )
    {
    }

    Scope<Renderer> mRenderer;
    Scope<RenderView> mView;
    u32 mFrames = 0;
};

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
    PlayerSettings& settings = *options.mSettings;
    settings.SetProjectActions( options.mActions );
    settings.SetLanguages( LanguagesIn( assets.Catalog() ) );
    // None the first time.
    if ( error_code error; fs::exists( options.mSettingsFile, error ) )
    {
        ifstream file( options.mSettingsFile, ios::binary );
        const string text = ( ostringstream() << file.rdbuf() ).str();
        for ( const string& problem : settings.Read( text ) )
            LogWarning( "{}:{}", PathToUtf8( options.mSettingsFile ), problem );
    }
    Scope<GamePlayer> player( new GamePlayer( app, assets, platform, audio, std::move( levels ), std::move( options ),
                                              std::move( *windowMaybe ) ) );
    player->ApplySettings();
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
      mSettings( std::move( options.mSettings ) ),
      mSettingsFile( std::move( options.mSettingsFile ) ),
      mNetwork( std::move( options.mNetwork ) ),
      mStartup( Gpu::Start( mWindow ) ),
      mView( CreateScope<RenderView>() )
{
}

void GamePlayer::WarmNext()
{
    if ( DrawUnseen( *mGpu, *mNext->mRenderer, *mNext->mView, *mWorld ) and ++mNext->mFrames < Next::cMostFrames )
        return;
    // Its view first: its textures are the old one's.
    mView = std::move( mNext->mView );
    mRenderer = std::move( mNext->mRenderer );
    mNext.reset();
}

GamePlayer::~GamePlayer()
{
    if ( mUnsavedForMaybe )
        SaveSettings();
}

void GamePlayer::MakeWorld( Scene scene, const AssetId& levelId )
{
    // The world before goes first: the new one's sounds and scripts are the
    // only ones.
    mWorld.reset();
    mWorld = CreateScope<World>( mApp, std::move( scene ), WorldOptions{ .mLevel = levelId } );
    mWorld->SetInput( WorldInput{ .mLatchStep = [this] { return mInput.LatchStep(); },
                                  .mLatchFrame = [this] { return mInput.LatchFrame(); } } );
    mWorld->Get<UiWorld>().SetClipboard( [this] { return mPlatform.ClipboardText(); } );
    // A frame of no time gathers what it shows, which starts the loads.
    mWorld->Frame( 0.0 );
    mLoadingForMaybe = 0.0;
    mSettledFrames = 0;
    mDrawnMaybe.reset();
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
        // A key waited for, to be bound: no one else's.
        if ( mSettings->Take( event ) )
            continue;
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
    mWindow.SetTextInput( ui.TakesText() );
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
    if ( const bool locked = mWorld->Get<Game>().CursorLocked(); locked != mCursorLocked )
    {
        mCursorLocked = locked;
        mWindow.SetCursorLocked( locked );
    }
}

void GamePlayer::ServeSettings( f64 elapsed )
{
    if ( mSettings->Changes() != mChangesApplied )
    {
        ApplySettings();
        // A slider being dragged changes every frame.
        mUnsavedForMaybe = 0.0;
    }
    else if ( mUnsavedForMaybe )
    {
        *mUnsavedForMaybe += elapsed;
        if ( *mUnsavedForMaybe > 0.5 )
            SaveSettings();
    }
}

void GamePlayer::ApplySettings()
{
    mChangesApplied = mSettings->Changes();
    bubble::ApplySettings( *mSettings, mInput );
    if ( const bool fullscreen = mSettings->Flag( "fullscreen" ); fullscreen != mFullscreen )
    {
        mFullscreen = fullscreen;
        mWindow.SetFullscreen( fullscreen );
    }
    if ( not mRenderer )
        return;
    mGpu->TrySurface()->SetVsync( mSettings->Flag( "vsync" ) and not mUnpaced );
    const RendererOptions options = OptionsOf( *mSettings );
    const f32 scale = mSettings->Number( "render_scale" );
    if ( options.mSamples != mRenderer->Options().mSamples )
    {
        if ( not mNext or mNext->mRenderer->Options() != options )
            mNext = CreateScope<Next>( *mGpu, mAssets, options );
        mNext->mView->SetScale( scale );
    }
    else
    {
        mNext.reset();
        if ( mRenderer->Options() != options )
            mRenderer->SetOptions( options );
    }
    mView->SetScale( scale );
}

void GamePlayer::SaveSettings()
{
    mUnsavedForMaybe.reset();
    if ( mSettingsFile.empty() )
        return;
    // Whole or not at all: a new file put in the old one's place.
    OsPath beside = mSettingsFile;
    beside += ".new";
    {
        ofstream file( beside, ios::binary | ios::trunc );
        file << mSettings->Write();
        file.close();
        if ( not file )
        {
            LogError( "{}: the settings could not be written", PathToUtf8( beside ) );
            return;
        }
    }
    error_code error;
    fs::rename( beside, mSettingsFile, error );
    if ( error )
        LogError( "{}: {}", PathToUtf8( mSettingsFile ), error.message() );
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
    mRenderer = CreateScope<Renderer>( *mGpu, mAssets, OptionsOf( *mSettings ) );
    ApplySettings();
    return true;
}

void GamePlayer::Draw()
{
    BUBBLE_PROFILE_ZONE();
    GpuSurface& surface = *mGpu->TrySurface();
    surface.Resize( mWindow.PixelSize() );
    const RenderScene& scene = mWorld->Get<RenderScene>();
    const auto tryAcquire = [&] {
        BUBBLE_PROFILE_ZONE_NAMED( "Wait for the picture" );
        return surface.TryAcquire();
    };
    // Presenting waits for the display, which paces the loop.
    if ( not scene.mCameras.empty() )
        if ( auto viewMaybe = tryAcquire() )
        {
            mRenderer->Draw(
                *mView, scene, scene.mCameras.front(),
                RenderTarget{ .mView = viewMaybe->Get(), .mSize = surface.Size(), .mFormat = surface.ViewFormat() },
                mWorld->Get<UiScene>() );
            {
                BUBBLE_PROFILE_ZONE_NAMED( "Present" );
                surface.Present();
            }
            ++mFramesDrawn;
            if ( mNext )
                WarmNext();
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

bool GamePlayer::Loading( f64 elapsed )
{
    // What never comes does not keep the player waiting for ever.
    constexpr f64 cLongest = 20.0;
    if ( not mLoadingForMaybe )
        return false;
    *mLoadingForMaybe += elapsed;
    const bool started = GpuReady();
    if ( started )
        mGpu->Poll();
    if ( not mError.empty() )
        return true;
    // Nothing more is drawn while the GPU is behind, or it would be further.
    if ( mDrawnMaybe and not mDrawnMaybe->Passed() and *mLoadingForMaybe < cLongest )
    {
#ifndef __EMSCRIPTEN__
        this_thread::sleep_for( chrono::milliseconds( 2 ) );
#endif
        return true;
    }
    const bool drawn = started and not mWorld->Get<RenderScene>().mCameras.empty();
    if ( const bool unseen = drawn and DrawUnseen( *mGpu, *mRenderer, *mView, *mWorld );
         unseen or not started or mAssets.LoadingCount() > 0 )
    {
        mSettledFrames = 0;
        mDrawnMaybe.reset();
    }
    else
        ++mSettledFrames;
    // What has come asks for more: a model for its own materials, a script
    // that starts for what it spawns. A frame of no time lets them.
    constexpr u32 cSettled = 3;
    if ( *mLoadingForMaybe < cLongest and mSettledFrames < cSettled )
    {
        if ( mSettledFrames > 0 )
            mWorld->Frame( 0.0 );
#ifndef __EMSCRIPTEN__
        // Nothing is presented, which would pace the loop.
        this_thread::sleep_for( chrono::milliseconds( 2 ) );
#endif
        return true;
    }
    if ( started and not mDrawnMaybe and *mLoadingForMaybe < cLongest )
    {
        mDrawnMaybe = mGpu->Fence();
        return true;
    }
    mDrawnMaybe.reset();
    LogInfo( "the level loaded in {:.2f} s", *mLoadingForMaybe );
    mLoadingForMaybe.reset();
    return false;
}

bool GamePlayer::Frame( f64 elapsed )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Game frame" );
    TakeInput();
    mApp.GetJobs().RunMainQueue();
    // While a level loads too, or the others would think this one gone.
    if ( mNetwork )
        mNetwork->Update();
    // A level's time begins as it is seen.
    if ( Loading( elapsed ) )
        return mError.empty() and not mPlatform.QuitRequested();
    mWorld->Frame( elapsed );
    mApp.GetJobs().RunMainQueue();
    ServeGame();
    ServeSettings( elapsed );
    // Another level: it is waited for from the next frame on.
    if ( GpuReady() and not mLoadingForMaybe )
    {
        mGpu->Poll();
        Draw();
    }
    return mError.empty() and not mPlatform.QuitRequested() and not mWorld->Get<Game>().QuitAsked();
}

expected<void, string> GamePlayer::TryPlay( const PlayOptions& options, function<void( f64 elapsed )> beforeFrame )
{
    // The first frames still make what the level needs: they are not what a
    // frame costs.
    constexpr u64 cWarm = 60;
    constexpr f64 cWarmSeconds = 2.0;
    // Not on the stack: on the web the frames come after this returns.
    struct Playing
    {
        PlayOptions mOptions;
        function<void( f64 elapsed )> mBeforeFrame;
        f64 mShown = 0;
        opt<ZoneTimings> mTimingsMaybe;
    };
    const auto playing = CreateRef<Playing>( options, std::move( beforeFrame ) );
    mUnpaced = options.mTimings;
    if ( options.mPlay == PlayOptions::Play::Join and mNetwork )
        mNetwork->Join( options.mAddress );
    else if ( options.mPlay == PlayOptions::Play::Host and mNetwork )
        if ( const auto hostedMaybe = mNetwork->TryHost( options.mServer ); not hostedMaybe )
            return unexpected( format( "others cannot join: {}", hostedMaybe.error() ) );
    mPlatform.Run( [this, playing]( f64 elapsed ) {
        Playing& now = *playing;
        if ( now.mTimingsMaybe )
            now.mTimingsMaybe->EndFrame();
        else if ( mFramesDrawn > 0 )
            now.mShown += elapsed;
        if ( now.mOptions.mTimings and not now.mTimingsMaybe and mFramesDrawn >= cWarm and now.mShown >= cWarmSeconds )
        {
            now.mTimingsMaybe.emplace();
            if ( not mGpu->StartTimings() )
                LogWarning( "this GPU has no clock: its passes are not timed" );
        }
        if ( now.mBeforeFrame )
            now.mBeforeFrame( elapsed );
        const bool first = mFramesDrawn == 0;
        const bool goesOn =
            Frame( elapsed ) and not( now.mOptions.mFramesMaybe and mFramesDrawn >= *now.mOptions.mFramesMaybe );
        if ( first and mFramesDrawn > 0 )
            Platform::HideLoading();
#ifdef __EMSCRIPTEN__
        // No one waits for what TryPlay answers: said here.
        if ( not mError.empty() )
        {
            LogError( "{}", mError );
            Platform::ShowError( "bubble", mError );
        }
#endif
        return goesOn;
    } );
#ifdef __EMSCRIPTEN__
    return {};
#else
    if ( not mError.empty() )
        return unexpected( mError );
    if ( playing->mTimingsMaybe )
    {
        LogInfo( "{}", playing->mTimingsMaybe->Describe() );
        if ( const auto gpuMaybe = mGpu->TryTimings() )
            LogInfo( "{}", gpuMaybe->Describe() );
    }
    if ( options.mScreenshot.empty() )
        return {};
    const auto pictureMaybe = TryScreenshot();
    if ( not pictureMaybe )
        return unexpected( format( "screenshot: {}", pictureMaybe.error() ) );
    ofstream( PathFromUtf8( options.mScreenshot ), ios::binary ) << *pictureMaybe;
    LogInfo( "{} written", options.mScreenshot );
    return {};
#endif
}

#ifndef __EMSCRIPTEN__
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
#endif
}
