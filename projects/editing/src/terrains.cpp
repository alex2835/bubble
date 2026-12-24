#include "bubble/editing/terrains.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/random.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <typeinfo>

namespace bubble
{
expected<OptRef<const TerrainAsset>, string> Terrains::TryOpen( const AssetId& terrainId )
{
    if ( const auto known = mOpen.find( terrainId ); known != mOpen.end() )
        return OptRef<const TerrainAsset>( known->second.mTerrain );
    const auto pathMaybe = mAssets.TryPathOf( terrainId );
    if ( not pathMaybe )
        return unexpected( format( "no asset {} in the project", terrainId.ToString() ) );
    const auto bytesMaybe = mFiles.TryRead( *pathMaybe );
    if ( not bytesMaybe )
        return unexpected( bytesMaybe.error() );
    auto terrainMaybe = TryReadTerrainAsset( *bytesMaybe );
    if ( not terrainMaybe )
        return unexpected( format( "{}: {}", pathMaybe->View(), terrainMaybe.error() ) );
    Open& open = mOpen[terrainId];
    open.mTerrain = std::move( *terrainMaybe );
    return OptRef<const TerrainAsset>( open.mTerrain );
}

void Terrains::Put( const AssetId& terrainId, TerrainAsset terrain )
{
    Open& open = mOpen[terrainId];
    open.mTerrain = std::move( terrain );
    open.mDirty = true;
    if ( mListener )
        mListener( terrainId, open.mTerrain );
}

void Terrains::Made( const AssetId& terrainId, TerrainAsset terrain )
{
    Put( terrainId, std::move( terrain ) );
    mOpen[terrainId].mDirty = false;
}

bool Terrains::IsDirty( const AssetId& terrainId ) const
{
    const auto known = mOpen.find( terrainId );
    return known != mOpen.end() and known->second.mDirty;
}

expected<void, string> Terrains::TrySave()
{
    for ( auto& [terrainId, open] : mOpen )
    {
        if ( not open.mDirty )
            continue;
        const auto pathMaybe = mAssets.TryPathOf( terrainId );
        if ( not pathMaybe )
            return unexpected(
                format( "no asset {} in the project: its terrain was not saved", terrainId.ToString() ) );
        if ( auto writtenMaybe = mFiles.TryWrite( *pathMaybe, WriteTerrainAsset( open.mTerrain ) ); not writtenMaybe )
            return unexpected( format( "{}: {}", pathMaybe->View(), writtenMaybe.error() ) );
        open.mDirty = false;
    }
    return {};
}

void Terrains::Revert( const AssetId& terrainId )
{
    if ( not IsDirty( terrainId ) )
        return;
    mOpen.erase( terrainId );
    const auto terrainMaybe = TryOpen( terrainId );
    if ( not terrainMaybe )
        LogError( "{}", terrainMaybe.error() );
    else if ( mListener )
        mListener( terrainId, **terrainMaybe );
}

void Terrains::Forget( const AssetId& terrainId )
{
    if ( not IsDirty( terrainId ) )
        mOpen.erase( terrainId );
}

namespace
{
// Squares of this many points a side, changed or not as a whole: what a
// step keeps.
constexpr u32 cPatchSide = 32;

struct Patch
{
    vector<f32> mHeights;
    vector<TerrainShares> mShares;
};

template <typename Fn>
void ForPoints( const TerrainAsset& terrain, uvec2 patch, const Fn& fn )
{
    const uvec2 to = glm::min( ( patch + 1u ) * cPatchSide, uvec2( terrain.mSide ) );
    for ( u32 row = patch.y * cPatchSide; row < to.y; ++row )
        for ( u32 column = patch.x * cPatchSide; column < to.x; ++column )
            fn( terrain.At( column, row ) );
}

Patch PatchOf( const TerrainAsset& terrain, uvec2 patch )
{
    Patch taken;
    ForPoints( terrain, patch, [&]( size_t at ) {
        taken.mHeights.push_back( terrain.mHeights[at] );
        taken.mShares.push_back( terrain.mShares[at] );
    } );
    return taken;
}

class TerrainCommand final : public Command
{
public:
    TerrainCommand( Terrains& terrains, const AssetId& terrainId, const function<void( TerrainAsset& )>& edit )
        : mTerrains( terrains ),
          mTerrainId( terrainId ),
          mEdit( edit )
    {
    }

    expected<void, string> TryDo( Scene& ) override
    {
        const auto openMaybe = mTerrains.TryOpen( mTerrainId );
        if ( not openMaybe )
            return unexpected( openMaybe.error() );
        const TerrainAsset& before = **openMaybe;
        TerrainAsset after = before;
        mEdit( after );
        mEdit = {};
        mSide = before.mSide;
        const u32 along = ( mSide + cPatchSide - 1 ) / cPatchSide;
        for ( u32 row = 0; row < along; ++row )
            for ( u32 column = 0; column < along; ++column )
            {
                const uvec2 patch( column, row );
                bool same = true;
                ForPoints( before, patch, [&]( size_t at ) {
                    same =
                        same and before.mHeights[at] == after.mHeights[at] and before.mShares[at] == after.mShares[at];
                } );
                if ( not same )
                    mPatches.emplace( pair<u32, u32>( row, column ),
                                      pair<Patch, Patch>( PatchOf( before, patch ), PatchOf( after, patch ) ) );
            }
        if ( not mPatches.empty() )
            mTerrains.Put( mTerrainId, std::move( after ) );
        return {};
    }

    void Undo( Scene& ) override { Lay( &pair<Patch, Patch>::first ); }
    void Redo( Scene& ) override { Lay( &pair<Patch, Patch>::second ); }

    bool Absorb( const Command& next ) override
    {
        if ( typeid( next ) != typeid( TerrainCommand ) )
            return false;
        const auto& more = static_cast<const TerrainCommand&>( next );
        if ( more.mTerrainId != mTerrainId or more.mSide != mSide )
            return false;
        for ( const auto& [place, patches] : more.mPatches )
            if ( const auto [at, added] = mPatches.try_emplace( place, patches ); not added )
                at->second.second = patches.second;
        return true;
    }

    bool Changed() const override { return not mPatches.empty(); }

private:
    void Lay( Patch pair<Patch, Patch>::* which )
    {
        const auto openMaybe = mTerrains.TryOpen( mTerrainId );
        // Its file gone, or another in its place: there is nothing the step
        // fits.
        if ( not openMaybe or ( *openMaybe )->mSide != mSide )
        {
            LogWarning( "a terrain's step has nothing to change: {}",
                        openMaybe ? "the terrain is of another size now"s : openMaybe.error() );
            return;
        }
        TerrainAsset terrain = **openMaybe;
        for ( const auto& [place, patches] : mPatches )
        {
            const Patch& patch = patches.*which;
            size_t from = 0;
            ForPoints( terrain, uvec2( place.second, place.first ), [&]( size_t at ) {
                terrain.mHeights[at] = patch.mHeights[from];
                terrain.mShares[at] = patch.mShares[from++];
            } );
        }
        mTerrains.Put( mTerrainId, std::move( terrain ) );
    }

    Terrains& mTerrains;
    AssetId mTerrainId;
    // Until it is done.
    function<void( TerrainAsset& )> mEdit;
    u32 mSide = 0;
    // As they were and as they are, by row and column.
    map<pair<u32, u32>, pair<Patch, Patch>> mPatches;
};

// Smooth numbers over the plane, -1 to 1.
f32 HillsAt( i32 seed, vec2 at )
{
    const vec2 corner = glm::floor( at );
    const vec2 f = at - corner;
    const vec2 s = f * f * f * ( f * ( f * 6.0f - 15.0f ) + 10.0f );
    const auto slope = [&]( i32 x, i32 z ) {
        const auto column = static_cast<u32>( static_cast<i32>( corner.x ) + x );
        const auto row = static_cast<u32>( static_cast<i32>( corner.y ) + z );
        Random numbers( ( u64{ column } << 32 ) | row, static_cast<u32>( seed ) );
        const f32 angle = numbers.Range( 0.0f, 6.2831853f );
        return glm::dot( vec2( cos( angle ), sin( angle ) ), f - vec2( x, z ) );
    };
    return glm::mix( glm::mix( slope( 0, 0 ), slope( 1, 0 ), s.x ), glm::mix( slope( 0, 1 ), slope( 1, 1 ), s.x ),
                     s.y ) *
           1.4142135f;
}

// `share` of the way to the whole of the point being `layer`'s.
void Cover( TerrainShares& shares, u32 layer, f32 share )
{
    u32 others = 0;
    for ( u32 at = 0; at < cTerrainLayers; ++at )
        if ( at != layer )
        {
            // Rounded down, so that a light brush gets there in the end.
            shares[at] = static_cast<u8>( static_cast<f32>( shares[at] ) * ( 1.0f - share ) );
            others += shares[at];
        }
    shares[layer] = static_cast<u8>( 255 - min( others, 255u ) );
}

constexpr array<pair<string_view, BrushTool>, 5> cTools{
    pair<string_view, BrushTool>{ "raise", BrushTool::Raise },
    pair<string_view, BrushTool>{ "lower", BrushTool::Lower },
    pair<string_view, BrushTool>{ "smooth", BrushTool::Smooth },
    pair<string_view, BrushTool>{ "flatten", BrushTool::Flatten },
    pair<string_view, BrushTool>{ "paint", BrushTool::Paint },
};
}

expected<void, string> TryEditTerrain( Document& document,
                                       Terrains& terrains,
                                       const AssetId& terrainId,
                                       const function<void( TerrainAsset& terrain )>& edit,
                                       string label )
{
    return document.GetHistory().TryDo( CreateScope<TerrainCommand>( terrains, terrainId, edit ), std::move( label ) );
}

opt<BrushTool> TryBrushTool( string_view name )
{
    for ( const auto& [known, tool] : cTools )
        if ( known == name )
            return tool;
    return nullopt;
}

string_view BrushName( BrushTool tool )
{
    return ranges::find( cTools, tool, &pair<string_view, BrushTool>::second )->first;
}

void Brush( TerrainAsset& terrain, const TerrainBrush& brush )
{
    if ( brush.mRadius <= 0.0f )
        return;
    const f32 half = terrain.Size() * 0.5f;
    const f32 last = static_cast<f32>( terrain.mSide - 1 );
    const vec2 low = ( brush.mPlace + half - brush.mRadius ) / terrain.mStep;
    const vec2 high = ( brush.mPlace + half + brush.mRadius ) / terrain.mStep;
    if ( high.x < 0.0f or high.y < 0.0f or low.x > last or low.y > last )
        return;
    const uvec2 from( glm::clamp( glm::ceil( low ), 0.0f, last ) );
    const uvec2 to( glm::clamp( glm::floor( high ), 0.0f, last ) );
    // What it smooths by: the ground before the dab, so no point sees its
    // neighbour smoothed already.
    vector<f32> before;
    if ( brush.mTool == BrushTool::Smooth )
        before = terrain.mHeights;
    for ( u32 row = from.y; row <= to.y; ++row )
        for ( u32 column = from.x; column <= to.x; ++column )
        {
            const vec2 place = vec2( column, row ) * terrain.mStep - half;
            const f32 off = glm::distance( place, brush.mPlace ) / brush.mRadius;
            if ( off >= 1.0f )
                continue;
            const f32 strength = ( 1.0f - off * off ) * ( 1.0f - off * off );
            const f32 share = clamp( brush.mAmount * strength, 0.0f, 1.0f );
            const size_t at = terrain.At( column, row );
            f32& height = terrain.mHeights[at];
            switch ( brush.mTool )
            {
                case BrushTool::Raise: height += brush.mAmount * strength; break;
                case BrushTool::Lower: height -= brush.mAmount * strength; break;
                case BrushTool::Smooth:
                {
                    f32 sum = 0;
                    f32 count = 0;
                    for ( u32 z = row > 1 ? row - 2 : 0; z <= min( row + 2, terrain.mSide - 1 ); ++z )
                        for ( u32 x = column > 1 ? column - 2 : 0; x <= min( column + 2, terrain.mSide - 1 ); ++x )
                        {
                            sum += before[terrain.At( x, z )];
                            ++count;
                        }
                    height = glm::mix( height, sum / count, share );
                    break;
                }
                case BrushTool::Flatten: height = glm::mix( height, brush.mHeight, share ); break;
                case BrushTool::Paint:
                    Cover( terrain.mShares[at], min( brush.mLayer, cTerrainLayers - 1 ), share );
                    break;
            }
        }
}

void MakeHills( TerrainAsset& terrain, const TerrainHills& hills )
{
    constexpr i32 cOctaves = 6;
    const f32 size = max( hills.mSize, terrain.mStep );
    const f32 fades = glm::mix( 0.2f, 0.65f, clamp( hills.mRoughness, 0.0f, 1.0f ) );
    f32 low = numeric_limits<f32>::max();
    f32 high = -numeric_limits<f32>::max();
    for ( u32 row = 0; row < terrain.mSide; ++row )
        for ( u32 column = 0; column < terrain.mSide; ++column )
        {
            const vec2 place = vec2( column, row ) * terrain.mStep;
            f32 sum = 0;
            f32 share = 1.0f;
            f32 across = size;
            for ( i32 octave = 0; octave < cOctaves and across > terrain.mStep * 2.0f; ++octave )
            {
                // Each turned by a corner of its own, so their squares do
                // not show.
                sum +=
                    HillsAt( hills.mSeed + octave * 101, place / across + static_cast<f32>( octave ) * 17.3f ) * share;
                share *= fades;
                across *= 0.5f;
            }
            terrain.mHeights[terrain.At( column, row )] = sum;
            low = min( low, sum );
            high = max( high, sum );
        }
    const f32 scale = high > low ? hills.mHeight / ( high - low ) : 0.0f;
    for ( f32& height : terrain.mHeights )
        height = ( height - low ) * scale;
}

void PaintSlopes( TerrainAsset& terrain, u32 layer, f32 angle )
{
    constexpr f32 cBlend = 0.08f;
    for ( u32 row = 0; row < terrain.mSide; ++row )
        for ( u32 column = 0; column < terrain.mSide; ++column )
        {
            const f32 steep = acos( clamp( terrain.NormalAt( column, row ).y, 0.0f, 1.0f ) );
            if ( const f32 share = glm::smoothstep( angle - cBlend, angle + cBlend, steep ); share > 0.0f )
                Cover( terrain.mShares[terrain.At( column, row )], min( layer, cTerrainLayers - 1 ), share );
        }
}
}
