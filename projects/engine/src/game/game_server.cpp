#include "bubble/game/game_server.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/process.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/thread.hpp"
#include "bubble/world/game.hpp"

namespace bubble
{
expected<Scope<GameServer>, string> GameServer::TryStart( App& app,
                                                          AssetRegistry& assets,
                                                          LevelLoader levels,
                                                          Ref<NetworkSession> network,
                                                          const GameServerOptions& options )
{
    auto sceneMaybe = levels.TryLoad( options.mLevel );
    if ( not sceneMaybe )
        return unexpected( std::move( sceneMaybe.error() ) );
    // Before the first world: it has no player from the start.
    ServerOptions server = options.mServer;
    server.mDedicated = true;
    if ( auto hostedMaybe = network->TryHost( server ); not hostedMaybe )
        return unexpected( format( "the server cannot listen: {}", hostedMaybe.error() ) );
    Scope<GameServer> made( new GameServer( app, assets, std::move( levels ), std::move( network ) ) );
    made->MakeWorld( std::move( *sceneMaybe ), options.mLevel );
    return made;
}

GameServer::GameServer( App& app, AssetRegistry& assets, LevelLoader levels, Ref<NetworkSession> network )
    : mApp( app ),
      mAssets( assets ),
      mLevels( std::move( levels ) ),
      mNetwork( std::move( network ) )
{
}

void GameServer::MakeWorld( Scene scene, const AssetId& levelId )
{
    mWorld.reset();
    mWorld = CreateScope<World>( mApp, std::move( scene ), WorldOptions{ .mLevel = levelId } );
    // A frame of no time starts the loads.
    mWorld->Frame( 0.0 );
    mLoadingForMaybe = 0.0;
}

bool GameServer::Frame( f64 elapsed )
{
    // What never comes does not keep the players waiting for ever.
    constexpr f64 cLongest = 20.0;
    mApp.GetJobs().RunMainQueue();
    mNetwork->Update();
    if ( mLoadingForMaybe )
    {
        *mLoadingForMaybe += elapsed;
        mWorld->Frame( 0.0 );
        if ( mAssets.LoadingCount() > 0 and *mLoadingForMaybe < cLongest )
            return true;
        LogInfo( "the level loaded in {:.2f} s", *mLoadingForMaybe );
        mLoadingForMaybe.reset();
    }
    mWorld->Frame( elapsed );
    mApp.GetJobs().RunMainQueue();
    if ( const auto levelIdMaybe = mWorld->Get<Game>().TakeLevelAsked() )
    {
        if ( auto levelMaybe = mLevels.TryLoad( *levelIdMaybe ) )
            MakeWorld( std::move( *levelMaybe ), *levelIdMaybe );
        else
            LogError( "game.load_level: {}", levelMaybe.error() );
    }
    return not mWorld->Get<Game>().QuitAsked();
}

void GameServer::Run( opt<f64> secondsMaybe, const function<void( f64 elapsed )>& beforeFrame )
{
    WatchForStop();
    const auto begun = chrono::steady_clock::now();
    const auto now = [&] { return chrono::duration<f64>( chrono::steady_clock::now() - begun ).count(); };
    constexpr f64 cFrame = 1.0 / 60.0;
    f64 last = now();
    f64 due = last + cFrame;
    while ( not StopAsked() and not( secondsMaybe and now() > *secondsMaybe ) )
    {
        const f64 at = now();
        const f64 elapsed = at - last;
        last = at;
        if ( beforeFrame )
            beforeFrame( elapsed );
        if ( not Frame( elapsed ) )
            break;
        // One long in the making is not made up for with a burst.
        due = max( due + cFrame, now() );
        this_thread::sleep_for( chrono::duration<f64>( due - now() ) );
    }
    mNetwork->Leave();
}
}
