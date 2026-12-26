#include "bubble/scripts/prefab_spawner.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scene/prefab.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
expected<Entity, string> PrefabSpawner::TrySpawn( const AssetId& prefabId, Entity parent, opt<vec3> positionMaybe )
{
    const string described = mAssets.Catalog().Describe( prefabId );
    const auto fail = [&]( string_view why ) { return unexpected( format( "spawn( {} ): {}", described, why ) ); };
    Kept& kept = mKept[prefabId];
    if ( not kept.mAssetRef or kept.mAssetRef.State() == AssetState::Failed )
        kept.mAssetRef = mAssets.Load<PrefabAsset>( prefabId );
    if ( kept.mAssetRef.State() == AssetState::Loading )
        kept.mAssetRef = mAssets.LoadNow<PrefabAsset>( prefabId );
    const auto assetMaybe = kept.mAssetRef.TryGet();
    if ( not assetMaybe )
        return fail( kept.mAssetRef.Entry().Error() );
    const ComponentTypes& componentTypes = mWorld.GetApp().GetComponentTypes();
    if ( not kept.mPrefab or kept.mVersion != kept.mAssetRef.Entry().Version() )
    {
        auto prefabMaybe = Prefab::TryParse( assetMaybe->mText, FileContext( componentTypes, mAssets.Catalog() ) );
        if ( not prefabMaybe )
            return fail( prefabMaybe.error() );
        kept.mPrefab = CreateRef<const Prefab>( std::move( *prefabMaybe ) );
        kept.mVersion = kept.mAssetRef.Entry().Version();
    }

    Scene& scene = mWorld.GetScene();
    if ( not scene.Alive( parent ) or not InTree( scene, parent ) )
        return fail( "its parent is gone" );
    const string path = kept.mAssetRef.Entry().Path().String();
    const size_t slash = path.rfind( '/' );
    const string file = path.substr( slash == string::npos ? 0 : slash + 1 );
    const Text name = Text::TryFrom( file.substr( 0, file.find( '.' ) ) ).value_or( Text() );
    const Entity root = Instantiate( scene, *kept.mPrefab, prefabId, parent, name, componentTypes );
    if ( positionMaybe )
    {
        if ( const auto transformMaybe = scene.TryGet<Transform>( root ) )
            transformMaybe->mPosition = *positionMaybe;
        else
            scene.Add<Transform>( root, Transform{ .mPosition = *positionMaybe } );
    }
    return root;
}
}
