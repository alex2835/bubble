#pragma once
#include "bubble/assets/asset_catalog.hpp"
#include "bubble/assets/terrain_asset.hpp"
#include "bubble/editing/document.hpp"
#include "bubble/import/project_files.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/function.hpp"
#include "bubble/types/opt_ref.hpp"

namespace bubble
{
// The project's terrains as the editor shapes them: read when first asked
// for, changed by steps of a document's history - the level's the terrain
// lies in -, and written when a level is saved. Whoever shows them listens:
// a brush is seen before anything is saved.
class Terrains
{
public:
    using Listener = function<void( const AssetId& terrainId, const TerrainAsset& terrain )>;

    Terrains( const ProjectFiles& files, const AssetCatalog& assets ) : mFiles( files ), mAssets( assets ) {}
    Terrains( const Terrains& ) = delete;
    Terrains& operator=( const Terrains& ) = delete;

    // Told of every change, undone and redone ones too.
    void SetListener( Listener listener ) { mListener = std::move( listener ); }

    // As it is now, its changes not saved among it. Good till the next
    // change.
    expected<OptRef<const TerrainAsset>, string> TryOpen( const AssetId& terrainId );
    // `terrain` in its place: what a step does. Not a step itself.
    void Put( const AssetId& terrainId, TerrainAsset terrain );

    // One just written to a file of its own.
    void Made( const AssetId& terrainId, TerrainAsset terrain );

    bool IsDirty( const AssetId& terrainId ) const;
    // Every one changed written to its file.
    expected<void, string> TrySave();
    // As its file has it again: a level closed without saving.
    void Revert( const AssetId& terrainId );
    // Its file was written by someone: read again when next asked for,
    // unless it has changes of its own.
    void Forget( const AssetId& terrainId );

private:
    struct Open
    {
        TerrainAsset mTerrain;
        bool mDirty = false;
    };

    const ProjectFiles& mFiles;
    const AssetCatalog& mAssets;
    Listener mListener;
    hmap<AssetId, Open> mOpen;
};

// `edit` done to the terrain as a step of the document's history, or part of
// its open group: what it changed is what is kept, so one more dab of a
// brush in a group costs what the brush covers. An edit that changes nothing
// is no step.
expected<void, string> TryEditTerrain( Document& document,
                                       Terrains& terrains,
                                       const AssetId& terrainId,
                                       const function<void( TerrainAsset& terrain )>& edit,
                                       string label );

enum class BrushTool : u8
{
    Raise,
    Lower,
    Smooth,
    Flatten,
    Paint,
};
// "raise", "lower", "smooth", "flatten", "paint".
opt<BrushTool> TryBrushTool( string_view name );
string_view BrushName( BrushTool tool );

// One dab of a brush: strongest in its middle, nothing at its edge.
struct TerrainBrush
{
    BrushTool mTool = BrushTool::Raise;
    // On the terrain, in its entity's X and Z; meters.
    vec2 mPlace{ 0.0f };
    f32 mRadius = 5.0f;
    // Meters raised or lowered in the middle; of the rest, the share of the
    // way there, 0 to 1.
    f32 mAmount = 0.1f;
    // What Flatten brings the ground to.
    f32 mHeight = 0;
    // What Paint covers it with, from 0.
    u32 mLayer = 0;
};
void Brush( TerrainAsset& terrain, const TerrainBrush& brush );

// Hills over the whole of it: up to `height` meters from the lowest to the
// highest, `size` meters from one to the next, another number other hills.
struct TerrainHills
{
    f32 mHeight = 20.0f;
    f32 mSize = 90.0f;
    // 0 smooth, 1 broken ground.
    f32 mRoughness = 0.4f;
    i32 mSeed = 1;
};
void MakeHills( TerrainAsset& terrain, const TerrainHills& hills );
// `layer`, from 0, where the ground is steeper than `angle`, in radians: rock
// on the slopes.
void PaintSlopes( TerrainAsset& terrain, u32 layer, f32 angle );
}
