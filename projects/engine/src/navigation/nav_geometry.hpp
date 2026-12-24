#pragma once
#include "bubble/assets/asset_id.hpp"
#include "bubble/assets/model_asset.hpp"
#include "bubble/core/name.hpp"
#include "bubble/render/scatter.hpp"
#include "bubble/render/terrain.hpp"
#include "bubble/scene/entity.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/matrix.hpp"
#include "bubble/types/opt_ref.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
class Scene;
}

// The level as navigation sees it: its colliders as triangles in the world,
// made from the components and not from the physics' bodies, so the editor,
// where no physics runs, sees the same ground.
namespace bubble::navigation
{
// What a collider is, to tell whether it changed.
struct ColliderKey
{
    enum class Kind : u8
    {
        Box,
        Sphere,
        Capsule,
        Convex,
        Mesh,
        // A scatter's.
        Trunks,
        Terrain,
    };

    Kind mKind = Kind::Box;
    // A box's size; a sphere's or a capsule's radius and height.
    vec3 mSize{ 0.0f };
    AssetId mModel = {};
    mat4 mWorld{ 1.0f };
    Name mLayer;
    // A scatter's, whose places are the world's already.
    Ref<const ScatterLayout> mTrunks = {};
    // A terrain's, as it was when it last came to rest.
    Ref<TerrainModels> mTerrain = {};
    u32 mTerrainSettled = 0;

    friend bool operator==( const ColliderKey&, const ColliderKey& ) = default;
};

// The entity's collider - the one that counts - as placed by `world`; its
// layer is its body's, `owner`'s. Nothing for an entity with none, or when
// the body is a trigger.
opt<ColliderKey> TryColliderOf( const Scene& scene, Entity entity, Entity owner, const mat4& world );
bool HasCollider( const Scene& scene, Entity entity );

struct NavSource
{
    ColliderKey mKey;
    // Three corners each, turning counter-clockwise seen from outside.
    vector<vec3> mTriangles;
    // Filled, whatever is inside it: a box's inside is no room.
    bool mSolid = false;
    vec3 mMin{ 0.0f };
    vec3 mMax{ 0.0f };
};

// `modelMaybe` is the key's model, for a kind that has one. A convex
// collider's hull is its model filled from its lowest to its highest at each
// place, near enough for walking round it.
NavSource SourceOf( const ColliderKey& key, OptRef<const ModelAsset> modelMaybe );
}
