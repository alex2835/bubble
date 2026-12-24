#include "nav_geometry.hpp"
#include "bubble/assets/model_primitives.hpp"
#include "bubble/physics/physics.hpp"
#include "bubble/scene/scene.hpp"
#include "bubble/types/algorithm.hpp"

namespace bubble::navigation
{
namespace
{
// Round shapes in this many bands: a tenth of a radius off at most.
constexpr u32 cRings = 8;

ModelAsset CapsuleModel( f32 radius, f32 height )
{
    ModelAsset capsule = MakeSphere( radius, cRings );
    // The two halves drawn apart; what was the waist is the cylinder.
    const f32 half = max( height * 0.5f - radius, 0.0f );
    for ( ModelVertex& vertex : capsule.mMeshes.front().mVertices )
        vertex.mPosition.y += vertex.mPosition.y > -radius * 0.01f ? half : -half;
    return capsule;
}

void AddModel( NavSource& source, const ModelAsset& model, const mat4& world )
{
    // A mirrored one's triangles turn the other way.
    const bool mirrored = glm::determinant( mat3( world ) ) < 0.0f;
    for ( const ModelMesh& mesh : model.mMeshes )
    {
        if ( mesh.mLods.empty() )
            continue;
        const vector<u32>& indices = mesh.mLods.front().mIndices;
        for ( size_t at = 0; at + 2 < indices.size(); at += 3 )
        {
            const auto corner = [&]( size_t which ) {
                return vec3( world * vec4( mesh.mVertices[indices[at + which]].mPosition, 1.0f ) );
            };
            source.mTriangles.push_back( corner( 0 ) );
            source.mTriangles.push_back( corner( mirrored ? 2 : 1 ) );
            source.mTriangles.push_back( corner( mirrored ? 1 : 2 ) );
        }
    }
}
}

namespace
{
bool HasTrunks( const Scene& scene, Entity entity )
{
    const auto scatterMaybe = scene.TryGet<ScatterRuntime>( entity );
    return scatterMaybe and not scatterMaybe->mLayout->mTrunks.empty();
}
}

bool HasCollider( const Scene& scene, Entity entity )
{
    return scene.Has<BoxCollider>( entity ) or scene.Has<SphereCollider>( entity ) or
           scene.Has<CapsuleCollider>( entity ) or scene.Has<ConvexCollider>( entity ) or
           scene.Has<MeshCollider>( entity ) or TryTerrain( scene, entity ) or HasTrunks( scene, entity );
}

opt<ColliderKey> TryColliderOf( const Scene& scene, Entity entity, Entity owner, const mat4& world )
{
    ColliderKey key;
    key.mWorld = world;
    key.mLayer = Collision{}.mLayer;
    if ( const auto collisionMaybe = scene.TryGet<Collision>( owner ) )
    {
        if ( collisionMaybe->mTrigger )
            return nullopt;
        key.mLayer = collisionMaybe->mLayer;
    }
    // In the physics' order: the first counts.
    if ( const auto boxMaybe = scene.TryGet<BoxCollider>( entity ) )
        key.mSize = boxMaybe->mSize;
    else if ( const auto sphereMaybe = scene.TryGet<SphereCollider>( entity ) )
    {
        key.mKind = ColliderKey::Kind::Sphere;
        key.mSize = vec3( sphereMaybe->mRadius );
    }
    else if ( const auto capsuleMaybe = scene.TryGet<CapsuleCollider>( entity ) )
    {
        key.mKind = ColliderKey::Kind::Capsule;
        key.mSize = vec3( capsuleMaybe->mRadius, capsuleMaybe->mHeight, capsuleMaybe->mRadius );
    }
    else if ( const auto convexMaybe = scene.TryGet<ConvexCollider>( entity ) )
    {
        key.mKind = ColliderKey::Kind::Convex;
        key.mModel = convexMaybe->mModel;
    }
    else if ( const auto meshMaybe = scene.TryGet<MeshCollider>( entity ) )
    {
        key.mKind = ColliderKey::Kind::Mesh;
        key.mModel = meshMaybe->mModel;
    }
    else if ( TryTerrain( scene, entity ) )
    {
        key.mKind = ColliderKey::Kind::Terrain;
        key.mTerrain = scene.Get<TerrainRuntime>( entity ).mModels;
        key.mTerrainSettled = key.mTerrain->Settled();
    }
    else if ( HasTrunks( scene, entity ) )
    {
        key.mKind = ColliderKey::Kind::Trunks;
        key.mTrunks = scene.Get<ScatterRuntime>( entity ).mLayout;
    }
    else
        return nullopt;
    return key;
}

NavSource SourceOf( const ColliderKey& key, OptRef<const ModelAsset> modelMaybe )
{
    NavSource source;
    source.mKey = key;
    source.mSolid = key.mKind != ColliderKey::Kind::Mesh and key.mKind != ColliderKey::Kind::Terrain;
    switch ( key.mKind )
    {
        case ColliderKey::Kind::Box: AddModel( source, MakeBox( key.mSize ), key.mWorld ); break;
        case ColliderKey::Kind::Sphere: AddModel( source, MakeSphere( key.mSize.x, cRings ), key.mWorld ); break;
        case ColliderKey::Kind::Capsule:
            AddModel( source, CapsuleModel( key.mSize.x, key.mSize.y ), key.mWorld );
            break;
        case ColliderKey::Kind::Trunks:
            for ( const auto& [foot, height] : key.mTrunks->mTrunks )
                AddModel( source, MakeBox( vec3( foot.w * 2.0f, height, foot.w * 2.0f ) ),
                          glm::translate( mat4( 1.0f ), vec3( foot ) + vec3( 0.0f, height * 0.5f, 0.0f ) ) );
            break;
        case ColliderKey::Kind::Terrain:
            if ( const auto groundMaybe = key.mTerrain->Ground( 0 ).TryGet() )
                AddModel( source, *groundMaybe, key.mWorld );
            break;
        case ColliderKey::Kind::Convex:
        case ColliderKey::Kind::Mesh:
            if ( modelMaybe )
                AddModel( source, *modelMaybe, key.mWorld );
            break;
    }
    if ( not source.mTriangles.empty() )
    {
        source.mMin = source.mMax = source.mTriangles.front();
        for ( const vec3 corner : source.mTriangles )
        {
            source.mMin = glm::min( source.mMin, corner );
            source.mMax = glm::max( source.mMax, corner );
        }
    }
    return source;
}
}
