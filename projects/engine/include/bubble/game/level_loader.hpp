#pragma once
#include "bubble/assets/asset_catalog.hpp"
#include "bubble/scene/component_types.hpp"
#include "bubble/scene/engine_file.hpp"
#include "bubble/scene/scene.hpp"
#include "bubble/types/function.hpp"

namespace bubble
{
// A game's levels by id: their files read - from a project's folder, from a
// built game's pak - and the prefabs their instances are of, those of each
// prefab the same way.
class LevelLoader
{
public:
    using Read = function<expected<string, string>( const AssetPath& path )>;

    // The types and the catalog outlive it.
    LevelLoader( Read read, const ComponentTypes& componentTypes, const AssetCatalog& catalog )
        : mRead( std::move( read ) ),
          mComponentTypes( componentTypes ),
          mCatalog( catalog )
    {
    }

    expected<Scene, string> TryLoad( const AssetId& levelId ) const;

private:
    expected<Ref<const Prefab>, string> TryPrefab( const AssetId& prefabId ) const;
    expected<pair<AssetPath, string>, string> TryText( const AssetId& assetId, string_view what ) const;

    Read mRead;
    const ComponentTypes& mComponentTypes;
    const AssetCatalog& mCatalog;
};
}
