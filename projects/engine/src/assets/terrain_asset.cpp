#include "bubble/assets/terrain_asset.hpp"
#include "bubble/assets/asset_registry.hpp"
#include "bubble/data/binary.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include <glm/geometric.hpp>

namespace bubble
{
namespace
{
constexpr string_view cMagic = "BTER";
constexpr u32 cVersion = 1;
}

vec3 TerrainAsset::PointAt( u32 column, u32 row ) const
{
    const f32 half = Size() * 0.5f;
    return vec3( static_cast<f32>( column ) * mStep - half, mHeights[At( column, row )],
                 static_cast<f32>( row ) * mStep - half );
}

vec3 TerrainAsset::NormalAt( u32 column, u32 row ) const
{
    const u32 left = column > 0 ? column - 1 : 0;
    const u32 right = min( column + 1, mSide - 1 );
    const u32 back = row > 0 ? row - 1 : 0;
    const u32 front = min( row + 1, mSide - 1 );
    const f32 alongX =
        ( mHeights[At( right, row )] - mHeights[At( left, row )] ) / ( static_cast<f32>( right - left ) * mStep );
    const f32 alongZ =
        ( mHeights[At( column, front )] - mHeights[At( column, back )] ) / ( static_cast<f32>( front - back ) * mStep );
    return glm::normalize( vec3( -alongX, 1.0f, -alongZ ) );
}

opt<f32> TerrainAsset::TryHeightAt( vec2 place ) const
{
    const f32 size = Size();
    const vec2 at = place + size * 0.5f;
    if ( not( at.x >= 0.0f and at.y >= 0.0f and at.x <= size and at.y <= size ) )
        return nullopt;
    const u32 column = min( static_cast<u32>( at.x / mStep ), mSide - 2 );
    const u32 row = min( static_cast<u32>( at.y / mStep ), mSide - 2 );
    const f32 x = at.x / mStep - static_cast<f32>( column );
    const f32 z = at.y / mStep - static_cast<f32>( row );
    const f32 near = mHeights[At( column, row )];
    const f32 far = mHeights[At( column + 1, row + 1 )];
    // The half of the square it is in.
    if ( x < z )
    {
        const f32 side = mHeights[At( column, row + 1 )];
        return near + ( side - near ) * z + ( far - side ) * x;
    }
    const f32 side = mHeights[At( column + 1, row )];
    return near + ( side - near ) * x + ( far - side ) * z;
}

opt<vec3> TerrainAsset::TryHit( vec3 from, vec3 direction, f32 farthest ) const
{
    // Half a square at a time, then between the last two: what is thinner
    // than that may be missed at a glance along the ground.
    const f32 stride = mStep * 0.5f;
    opt<pair<f32, f32>> aboveMaybe;
    for ( f32 along = 0.0f; along <= farthest; along += stride )
    {
        const vec3 at = from + direction * along;
        const auto heightMaybe = TryHeightAt( vec2( at.x, at.z ) );
        if ( not heightMaybe )
        {
            aboveMaybe.reset();
            continue;
        }
        const f32 over = at.y - *heightMaybe;
        if ( over > 0.0f )
        {
            aboveMaybe = pair<f32, f32>( along, over );
            continue;
        }
        if ( not aboveMaybe )
        {
            // Come in under it, from the side or from below: not from above.
            if ( along == 0.0f )
                return nullopt;
            continue;
        }
        f32 low = aboveMaybe->first;
        f32 high = along;
        for ( int halving = 0; halving < 16; ++halving )
        {
            const f32 middle = ( low + high ) * 0.5f;
            const vec3 there = from + direction * middle;
            const auto groundMaybe = TryHeightAt( vec2( there.x, there.z ) );
            ( groundMaybe and there.y <= *groundMaybe ? high : low ) = middle;
        }
        return from + direction * high;
    }
    return nullopt;
}

TerrainAsset MakeTerrain( u32 side, f32 step )
{
    if ( side < cLeastTerrainSide or side > cMostTerrainSide or not( step > 0.0f ) )
        throw logic_error( format( "MakeTerrain of {} points a side, {} meters apart", side, step ) );
    const size_t count = size_t{ side } * side;
    return TerrainAsset{ .mSide = side,
                         .mStep = step,
                         .mHeights = vector<f32>( count, 0.0f ),
                         .mShares = vector<TerrainShares>( count, TerrainShares{ 255, 0, 0, 0 } ) };
}

string WriteTerrainAsset( const TerrainAsset& terrain )
{
    BinaryWriter writer;
    writer.Bytes( cMagic );
    writer.U32( cVersion );
    writer.U32( terrain.mSide );
    writer.F32( terrain.mStep );
    for ( const f32 height : terrain.mHeights )
        writer.F32( height );
    for ( const TerrainShares& shares : terrain.mShares )
        writer.Bytes( span<const u8>( shares ) );
    return writer.Take();
}

expected<TerrainAsset, string> TryReadTerrainAsset( string_view bytes )
{
    BinaryReader reader( bytes );
    if ( reader.TryBytes( cMagic.size() ) != cMagic )
        return unexpected( "not a terrain: it does not begin with BTER"s );
    const auto versionMaybe = reader.TryU32();
    if ( versionMaybe != cVersion )
        return unexpected(
            format( "a terrain of version {}, this engine reads {}", versionMaybe.value_or( 0 ), cVersion ) );
    const auto sideMaybe = reader.TryU32();
    const auto stepMaybe = reader.TryF32();
    if ( not sideMaybe or not stepMaybe )
        return unexpected( "cut short"s );
    if ( *sideMaybe < cLeastTerrainSide or *sideMaybe > cMostTerrainSide )
        return unexpected(
            format( "{} points a side: from {} to {}", *sideMaybe, cLeastTerrainSide, cMostTerrainSide ) );
    if ( not( *stepMaybe > 0.0f ) or not isfinite( *stepMaybe ) )
        return unexpected( format( "{} meters between its points: above 0", *stepMaybe ) );
    TerrainAsset terrain{ .mSide = *sideMaybe, .mStep = *stepMaybe, .mHeights = {}, .mShares = {} };
    const size_t count = size_t{ terrain.mSide } * terrain.mSide;
    if ( const u64 wanted = u64{ count } * ( sizeof( f32 ) + sizeof( TerrainShares ) ); reader.Left() != wanted )
        return unexpected( format( "{} bytes of heights and layers, not {}", reader.Left(), wanted ) );
    terrain.mHeights.reserve( count );
    for ( size_t at = 0; at < count; ++at )
    {
        const f32 height = *reader.TryF32();
        if ( not isfinite( height ) )
            return unexpected( format( "the height of point {} is no number", at + 1 ) );
        terrain.mHeights.push_back( height );
    }
    terrain.mShares.reserve( count );
    const string_view shares = *reader.TryBytes( count * sizeof( TerrainShares ) );
    for ( size_t at = 0; at < count; ++at )
    {
        TerrainShares& into = terrain.mShares.emplace_back();
        for ( u32 layer = 0; layer < cTerrainLayers; ++layer )
            into[layer] = static_cast<u8>( shares[at * cTerrainLayers + layer] );
    }
    return terrain;
}

void RegisterTerrainLoader( AssetRegistry& registry )
{
    registry.RegisterLoader<TerrainAsset>( cTerrainKind, []( string_view bytes, const AssetPath& path ) {
        auto terrainMaybe = TryReadTerrainAsset( bytes );
        if ( not terrainMaybe )
            return expected<TerrainAsset, string>(
                unexpected( format( "{}: {}", path.View(), terrainMaybe.error() ) ) );
        return terrainMaybe;
    } );
}
}
