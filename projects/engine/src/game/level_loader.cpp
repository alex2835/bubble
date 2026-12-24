#include "bubble/game/level_loader.hpp"
#include "bubble/scene/prefab.hpp"
#include "bubble/scene/scene_file.hpp"
#include "bubble/types/format.hpp"

namespace bubble
{
expected<pair<AssetPath, string>, string> LevelLoader::TryText( const AssetId& assetId, string_view what ) const
{
    const auto pathMaybe = mCatalog.TryPathOf( assetId );
    if ( not pathMaybe )
        return unexpected( format( "no {} {} in the project", what, assetId.ToString() ) );
    auto textMaybe = mRead( *pathMaybe );
    if ( not textMaybe )
        return unexpected( format( "{}: {}", pathMaybe->View(), textMaybe.error() ) );
    return pair<AssetPath, string>( *pathMaybe, std::move( *textMaybe ) );
}

expected<Ref<const Prefab>, string> LevelLoader::TryPrefab( const AssetId& prefabId ) const
{
    const auto textMaybe = TryText( prefabId, "prefab" );
    if ( not textMaybe )
        return unexpected( textMaybe.error() );
    const auto prefabs = [this]( const AssetId& id ) { return TryPrefab( id ); };
    auto prefabMaybe = Prefab::TryParse( textMaybe->second, FileContext( mComponentTypes, mCatalog, prefabs ) );
    if ( not prefabMaybe )
        return unexpected( format( "{}:{}", textMaybe->first.View(), prefabMaybe.error() ) );
    return CreateRef<const Prefab>( std::move( *prefabMaybe ) );
}

expected<Scene, string> LevelLoader::TryLoad( const AssetId& levelId ) const
{
    const auto textMaybe = TryText( levelId, "level" );
    if ( not textMaybe )
        return unexpected( textMaybe.error() );
    const auto prefabs = [this]( const AssetId& id ) { return TryPrefab( id ); };
    auto sceneMaybe = TryLoadScene( textMaybe->second, FileContext( mComponentTypes, mCatalog, prefabs ) );
    if ( not sceneMaybe )
        return unexpected( format( "{}:{}", textMaybe->first.View(), sceneMaybe.error() ) );
    return std::move( *sceneMaybe );
}
}
