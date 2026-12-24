#pragma once
#include "bubble/types/containers.hpp"
#include "bubble/types/math.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
class AssetRegistry;

// What a place of a terrain is covered with: the shares of its four layers,
// 255 the whole of it.
constexpr u32 cTerrainLayers = 4;
using TerrainShares = array<u8, cTerrainLayers>;

// Ground as heights on a square grid, and what covers it at each of its
// points. It lies around its entity, X along a row, Z from row to row; its
// squares are cut in two from the corner nearest -X and -Z to the opposite
// one, wherever it is drawn, stood on or asked.
struct TerrainAsset
{
    // Points along a side, one more than squares.
    u32 mSide = 0;
    // Meters between two.
    f32 mStep = 1.0f;
    // Row by row, mSide of them each.
    vector<f32> mHeights;
    vector<TerrainShares> mShares;

    // Meters along a side.
    f32 Size() const { return static_cast<f32>( mSide - 1 ) * mStep; }
    size_t At( u32 column, u32 row ) const { return size_t{ row } * mSide + column; }
    // A point as the terrain's entity has it.
    vec3 PointAt( u32 column, u32 row ) const;
    vec3 NormalAt( u32 column, u32 row ) const;
    // Over a place, in the entity's X and Z; nothing off its edge.
    opt<f32> TryHeightAt( vec2 place ) const;
    // Where a ray meets it first, all in the entity's space; `direction` of
    // unit length.
    opt<vec3> TryHit( vec3 from, vec3 direction, f32 farthest ) const;

    friend bool operator==( const TerrainAsset&, const TerrainAsset& ) = default;
};

constexpr u32 cLeastTerrainSide = 2;
constexpr u32 cMostTerrainSide = 2049;

// Flat, all of the first layer.
TerrainAsset MakeTerrain( u32 side, f32 step );

constexpr string_view cTerrainKind = "terrain";
constexpr string_view cTerrainExtension = ".terrain";

// A .terrain file and the imported terrain alike: "BTER", the version, the
// side, the step, the heights, the shares, little-endian.
string WriteTerrainAsset( const TerrainAsset& terrain );
// The error says what is wrong: cut short, another version, a side out of
// bounds, a height that is no number.
expected<TerrainAsset, string> TryReadTerrainAsset( string_view bytes );

// Teaches the registry terrains: <id>.terrain.
void RegisterTerrainLoader( AssetRegistry& registry );
}
