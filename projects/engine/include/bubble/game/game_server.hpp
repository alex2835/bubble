#pragma once
#include "bubble/assets/asset_registry.hpp"
#include "bubble/game/level_loader.hpp"
#include "bubble/network/network_session.hpp"
#include "bubble/types/function.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
struct GameServerOptions
{
    // The level it starts with.
    AssetId mLevel;
    // Dedicated, whatever this says.
    ServerOptions mServer;
};

// A game run for others to join: no window, no picture, no player here - its
// worlds, their physics and scripts, and the network. What GamePlayer is to
// a player, this is to a machine that serves; bubble_game and bubble_runner
// run one with --server.
class GameServer
{
public:
    // All outlive it. `network` is the session of the App's network module.
    static expected<Scope<GameServer>, string> TryStart( App& app,
                                                         AssetRegistry& assets,
                                                         LevelLoader levels,
                                                         Ref<NetworkSession> network,
                                                         const GameServerOptions& options );

    // Sixty frames a second until a script quits, the process is asked to
    // stop, or `seconds` have gone, when given. `beforeFrame` hears each
    // frame's seconds first.
    void Run( opt<f64> secondsMaybe = {}, const function<void( f64 elapsed )>& beforeFrame = {} );
    // `elapsed` seconds of it. False once it is over.
    bool Frame( f64 elapsed );

    World& GetWorld() { return *mWorld; }

private:
    GameServer( App& app, AssetRegistry& assets, LevelLoader levels, Ref<NetworkSession> network );

    void MakeWorld( Scene scene, const AssetId& levelId );

    App& mApp;
    AssetRegistry& mAssets;
    LevelLoader mLevels;
    Ref<NetworkSession> mNetwork;
    Scope<World> mWorld;
    // A level's time begins once all of it is in.
    opt<f64> mLoadingForMaybe;
};
}
