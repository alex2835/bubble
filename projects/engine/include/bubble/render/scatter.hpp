#pragma once
#include "bubble/assets/asset_id.hpp"
#include "bubble/assets/asset_registry.hpp"
#include "bubble/assets/material_asset.hpp"
#include "bubble/assets/model_asset.hpp"
#include "bubble/scene/entity.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/math.hpp"
#include "bubble/types/matrix.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
struct ModuleType;
class ComponentTypes;
class Reflection;
class Scene;

// Models strewn over the ground: a wood, stones, flowers. The ground is the
// entity's own model or terrain or, with none, the nearest up the tree that has one, so
// one field carries as many of these as it has children. Where each stands
// follows from these fields and the ground alone: the same on every machine
// and in every run.
struct Scatter
{
    // Each place takes one of them.
    vector<AssetId> mModels = {};
    // On a hundred square meters.
    f32 mDensity = 2.0f;
    f32 mMinScale = 0.8f;
    f32 mMaxScale = 1.2f;
    // 0 as even as they come, 1 in groves with nothing between them.
    f32 mPatches = 0;
    // Meters across a grove.
    f32 mPatchSize = 20.0f;
    // None on steeper ground; radians, edited as degrees.
    f32 mMaxSlope = 0.6108652f; // 35°
    // 0 upright, 1 square to the ground.
    f32 mLean = 0;
    // Meters into the ground, by its scale.
    f32 mSink = 0;
    // Another number, another wood.
    i32 mSeed = 1;
    // Meters from the eye they are seen to.
    f32 mDistance = 200.0f;
    bool mCastsShadows = true;
    // Far off, a heavy model is a picture of itself.
    bool mImpostors = true;
    // The radius of the trunk nobody walks through, by its scale; 0 lets
    // them.
    f32 mTrunk = 0;
    // Over a terrain: where its layer of this number is, from 1; 0 is all of
    // it.
    i32 mLayer = 0;
};

// One of them: where it stands, and which model it is.
struct ScatterPlace
{
    mat4 mWorld{ 1.0f };
    f32 mScale = 1;
    u32 mModel = 0;
};

// Places near one another, for a look at them all at once: the box their
// feet are in.
struct ScatterCell
{
    vec3 mMin{ 0.0f };
    vec3 mMax{ 0.0f };
    u32 mFirst = 0;
    u32 mCount = 0;
};

// A Scatter worked out. Shared, so nothing copies it: made anew when
// something of it changes.
struct ScatterLayout
{
    vector<AssetRef<ModelAsset>> mModels;
    // Of each model, by mesh: its own.
    vector<vector<AssetRef<MaterialAsset>>> mMaterials;
    // Cell by cell.
    vector<ScatterPlace> mPlaces;
    vector<ScatterCell> mCells;
    // What stands in the way of who walks, in the world: a trunk's foot, its
    // radius in w, and its height.
    vector<pair<vec4, f32>> mTrunks;
};

// An entity's, once its models and its ground are in: runtime, never saved.
struct ScatterRuntime
{
    Ref<const ScatterLayout> mLayout;
};

// Which scatters of a scene are other than when last asked: for a module
// that builds from their trunks. One that is gone is told of too.
class ScatterWatch
{
public:
    vector<Entity> Changed( const Scene& scene );

private:
    hmap<Entity, Ref<const ScatterLayout>> mSeen;
};

// Where they stand on `ground`, placed by `world`: `boxes` are the models',
// one at least. No more than cMostPlaces of them.
constexpr u32 cMostPlaces = 100000;
ScatterLayout PlacesOf( const Scatter& scatter,
                        const ModelAsset& ground,
                        const mat4& world,
                        const vector<OptRef<const ModelAsset>>& models );

// scatter for files and the editor: RenderModule's, among the rest of what
// is drawn.
void DescribeScatter( Reflection& reflection, ComponentTypes& componentTypes );

// Keeps each scatter's ScatterRuntime in step with it: before the modules
// that take it - navigation, physics, render.
ModuleType ScatterModule( AssetRegistry& assets );
}
