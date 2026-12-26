#pragma once
#include "bubble/assets/asset_registry.hpp"
#include "bubble/assets/prefab_asset.hpp"
#include "bubble/scene/entity.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/math.hpp"

namespace bubble
{
class Prefab;
class World;

// Makes prefabs' instances in a running world: what spawn() in a script
// does, and a service of the world for the engine's own code. A prefab
// spawned once is held and parsed once a version.
class PrefabSpawner
{
public:
    PrefabSpawner( World& world, AssetRegistry& assets ) : mWorld( world ), mAssets( assets ) {}

    // An instance under `parent`, named after the prefab's file, its root at
    // `position` when one is given. It is in the world at once; its modules
    // - its scripts, its bodies - hear of it at the world's next turn. One
    // not loaded yet loads now where that can be done here and now - not on
    // the web, where it has to be loaded first: a prop of a script is.
    expected<Entity, string> TrySpawn( const AssetId& prefabId, Entity parent, opt<vec3> positionMaybe = {} );

private:
    struct Kept
    {
        AssetRef<PrefabAsset> mAssetRef;
        u32 mVersion = 0;
        Ref<const Prefab> mPrefab;
    };

    World& mWorld;
    AssetRegistry& mAssets;
    hmap<AssetId, Kept> mKept;
};
}
