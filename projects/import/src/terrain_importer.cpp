#include "bubble/import/terrain_importer.hpp"
#include "bubble/assets/terrain_asset.hpp"
#include "bubble/types/format.hpp"

namespace bubble
{
Importer TerrainImporter()
{
    return Importer{
        .mExtension = string( cTerrainExtension ),
        .mKind = string( cTerrainKind ),
        .mVersion = 1,
        .mImport = []( string_view source, const Json&, const AssetPath& path ) -> expected<ImportedAsset, string> {
            if ( const auto terrainMaybe = TryReadTerrainAsset( source ); not terrainMaybe )
                return unexpected( format( "{}: {}", path.View(), terrainMaybe.error() ) );
            return string( source );
        },
    };
}
}
