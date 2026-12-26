#pragma once
#include "bubble/assets/asset_registry.hpp"
#include "bubble/game/player_settings.hpp"
#include "bubble/localization/localization.hpp"
#include "bubble/network/network_session.hpp"
#include "bubble/scripts/script_module.hpp"
#include "bubble/world/app.hpp"

// What everything that plays a project sets up alike - a built game, the
// runner, the editor -, so they never differ in what a game is.
namespace bubble
{
class AudioDevice;

// Every module the engine has, in the frame's order of their work:
// transforms, the network, scripts, physics, sound, animation, the UI,
// rendering, the game service, the player's settings, the texts of its
// languages - an own Localization and session when none is given. The
// registry and the device outlive the App's worlds.
void AddEngineModules( App& app,
                       AssetRegistry& assets,
                       AudioDevice& audio,
                       ScriptModuleOptions scripts,
                       Ref<PlayerSettings> settings = CreateRef<PlayerSettings>(),
                       Ref<Localization> localization = {},
                       Ref<NetworkSession> network = {} );

// Every loader the engine has, for what the importers wrote.
void RegisterEngineLoaders( AssetRegistry& assets );
}
