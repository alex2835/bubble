#pragma once
#include "bubble/assets/asset_id.hpp"
#include "bubble/assets/asset_registry.hpp"
#include "bubble/assets/material_asset.hpp"
#include "bubble/assets/model_asset.hpp"
#include "bubble/assets/terrain_asset.hpp"
#include "bubble/assets/texture_asset.hpp"
#include "bubble/scene/entity.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/thread.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
struct ModuleType;
class ComponentTypes;
class Reflection;
class Scene;

// Ground made of heights: hills, a valley, banks, drawn, stood on and
// walked over. What its points are covered with is up to four layers, each a
// material; grass and scatters may keep to one of them.
struct Terrain
{
    AssetId mAsset;
    // The first covers what no other does. One not chosen is a plain color.
    vector<AssetId> mLayers = {};
    // Meters a layer's image goes across.
    f32 mTile = 4.0f;
    bool mCastsShadows = true;
};

// A terrain made ready to draw, in pieces, each with its levels of detail;
// and as ground for what stands on it. One for all the worlds that show the
// same terrain.
class TerrainModels
{
public:
    TerrainModels( AssetRegistry& assets, const AssetId& terrainId );

    // In step with the terrain, the pieces changed made again.
    void Refresh();
    const AssetRef<TerrainAsset>& Asset() const { return mAsset; }
    const vector<AssetRef<ModelAsset>>& Pieces() const { return mPieces; }
    const AssetRef<TextureAsset>& SharesMap() const { return mSharesMap; }
    // Moves on when the terrain has changed and rests: what takes long to
    // build on it waits till a brush is lifted. 0 before there is any.
    u32 Settled() const { return mSettled; }
    // The whole of it with no levels of detail or, from 1, where its layer
    // of that number covers it by half at least.
    AssetRef<ModelAsset> Ground( u32 layer );

private:
    struct GroundModel
    {
        AssetId mId = AssetId::Generate();
        AssetRef<ModelAsset> mModel;
        u32 mSettled = 0;
    };

    AssetRegistry& mAssets;
    AssetRef<TerrainAsset> mAsset;
    opt<u32> mSeenMaybe;
    // What the pieces were made from.
    TerrainAsset mMade;
    vector<AssetId> mPieceIds;
    vector<AssetRef<ModelAsset>> mPieces;
    AssetId mSharesMapId = AssetId::Generate();
    AssetRef<TextureAsset> mSharesMap;
    bool mResting = true;
    chrono::steady_clock::time_point mChangedAt;
    u32 mSettled = 0;
    array<GroundModel, cTerrainLayers + 1> mGrounds;
};

// Its pieces, row by row: what TerrainModels keeps, for tests.
constexpr u32 cTerrainPieceSquares = 64;
ModelAsset TerrainPiece( const TerrainAsset& terrain, u32 column, u32 row );
ModelAsset TerrainGround( const TerrainAsset& terrain, u32 layer );

// An entity's, once its terrain is in: runtime, never saved.
struct TerrainRuntime
{
    Ref<TerrainModels> mModels;
    // Its layers as one; nothing while they load.
    AssetRef<MaterialAsset> mMaterial;
};

// Whether the entity is a terrain that is in memory: what physics and
// navigation stand on.
OptRef<const TerrainAsset> TryTerrain( const Scene& scene, Entity entity );

// A `layer` field as TerrainModels::Ground takes it: what it cannot be is
// the nearest that can.
u32 LayerOf( i32 field );

// Which terrains of a scene are other than when last asked, as
// ScatterWatch's scatters: once they rest.
class TerrainWatch
{
public:
    vector<Entity> Changed( const Scene& scene );

private:
    hmap<Entity, pair<Ref<TerrainModels>, u32>> mSeen;
};

// terrain for files and the editor: RenderModule's, among the rest of what
// is drawn.
void DescribeTerrain( Reflection& reflection, ComponentTypes& componentTypes );

// Keeps each terrain's TerrainRuntime in step with it: before the modules
// that take it - scatter, navigation, physics, render.
ModuleType TerrainModule( AssetRegistry& assets );
}
