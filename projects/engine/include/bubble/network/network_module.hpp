#pragma once
#include "bubble/network/network_session.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/world/module.hpp"

namespace bubble
{
// An entity every machine that plays the level has: one the level file has
// it on, or a prefab with it on its root, spawned by the server and so by
// all. One machine moves it - its owner's - and the others show it where it
// was a moment ago; of its script, what `synced` and `owned` declare is the
// same on all. The rest of it - its model, its particles, its other
// components - each machine has by itself.
struct Networked
{
    // The player whose machine moves it; NetworkSession::cServer for the
    // server's own.
    i32 mOwner = 0;
};

// Worlds that play together through the session, one a process: added
// before the scripts, so that what came is there when they run. With the
// session offline a world is a server with one player.
ModuleType NetworkModule( Ref<NetworkSession> session );
}
