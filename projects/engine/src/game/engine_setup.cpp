#include "bubble/game/engine_setup.hpp"
#include "bubble/animation/animation.hpp"
#include "bubble/animation/animation_assets.hpp"
#include "bubble/assets/font_asset.hpp"
#include "bubble/assets/material_asset.hpp"
#include "bubble/assets/model_asset.hpp"
#include "bubble/assets/prefab_asset.hpp"
#include "bubble/assets/shader_asset.hpp"
#include "bubble/assets/terrain_asset.hpp"
#include "bubble/assets/texture_asset.hpp"
#include "bubble/audio/audio.hpp"
#include "bubble/navigation/navigation.hpp"
#include "bubble/network/network_module.hpp"
#include "bubble/physics/physics.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/render/scatter.hpp"
#include "bubble/render/terrain.hpp"
#include "bubble/scripts/script_asset.hpp"
#include "bubble/ui/ui.hpp"
#include "bubble/world/game.hpp"
#include "bubble/world/transform.hpp"

namespace bubble
{
void AddEngineModules( App& app,
                       AssetRegistry& assets,
                       AudioDevice& audio,
                       ScriptModuleOptions scripts,
                       Ref<PlayerSettings> settings,
                       Ref<Localization> localization,
                       Ref<NetworkSession> network )
{
    if ( not localization )
        localization = CreateRef<Localization>( assets );
    if ( not network )
        network = CreateRef<NetworkSession>( NetworkSessionOptions{ .mGame = scripts.mGameVersion } );
    app.AddModule( TransformModule() );
    // Before the scripts: what came from other machines is there for them.
    app.AddModule( NetworkModule( std::move( network ) ) );
    app.AddModule( ScriptModule( assets, std::move( scripts ) ) );
    app.AddModule( TerrainModule( assets ) );
    app.AddModule( ScatterModule( assets ) );
    app.AddModule( NavigationModule( assets ) );
    app.AddModule( PhysicsModule( assets ) );
    app.AddModule( AudioModule( assets, audio ) );
    app.AddModule( AnimationModule( assets ) );
    // Before the UI, which shows its texts.
    app.AddModule( LocalizationModule( std::move( localization ), settings ) );
    app.AddModule( UiModule( assets ) );
    app.AddModule( RenderModule( assets ) );
    app.AddModule( GameModule() );
    app.AddModule( PlayerSettingsModule( std::move( settings ), audio ) );
}

void RegisterEngineLoaders( AssetRegistry& assets )
{
    RegisterModelLoader( assets );
    RegisterMaterialLoader( assets );
    RegisterShaderLoader( assets );
    RegisterTextureLoader( assets );
    RegisterScriptLoader( assets );
    RegisterPrefabLoader( assets );
    RegisterSoundLoader( assets );
    RegisterAnimationLoaders( assets );
    RegisterFontLoader( assets );
    RegisterLanguageLoader( assets );
    RegisterTerrainLoader( assets );
}
}
