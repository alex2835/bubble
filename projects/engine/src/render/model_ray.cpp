#include "bubble/render/model_ray.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/types/algorithm.hpp"

namespace bubble
{
namespace
{
// How far along `way` from `from` it meets the triangle, a share of `way`,
// and how near its corners b and c, from either side.
opt<vec3> TryTriangle( vec3 from, vec3 way, vec3 a, vec3 b, vec3 c )
{
    const vec3 ab = b - a;
    const vec3 ac = c - a;
    const vec3 across = glm::cross( way, ac );
    const f32 facing = glm::dot( ab, across );
    if ( abs( facing ) < 1e-12f )
        return nullopt;
    const vec3 s = ( from - a ) / facing;
    const f32 v = glm::dot( s, across );
    const vec3 q = glm::cross( s, ab );
    const f32 w = glm::dot( way, q );
    const f32 t = glm::dot( ac, q );
    if ( v < 0.0f or w < 0.0f or v + w > 1.0f or t < 0.0f or t > 1.0f )
        return nullopt;
    return vec3( t, v, w );
}

// The coarsest level that strays no more than half a centimeter.
const ModelLod& LevelOf( const ModelMesh& mesh, f32 scale )
{
    constexpr f32 cStray = 0.005f;
    size_t level = 0;
    while ( level + 1 < mesh.mLods.size() and mesh.mLods[level + 1].mError * scale <= cStray )
        ++level;
    return mesh.mLods[level];
}
}

opt<ModelHit> TryHitModel( const ModelAsset& model, span<const mat4> skin, const mat4& world, vec3 from, vec3 to )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Render: ray on a model" );
    // In the model's space, where a share of the way is the same share.
    const mat4 toModel = glm::inverse( world );
    const vec3 start( toModel * vec4( from, 1.0f ) );
    const vec3 way = vec3( toModel * vec4( to, 1.0f ) ) - start;
    const f32 scale = glm::length( vec3( world[1] ) );

    const auto matrixOf = [&]( u32 joint ) {
        return skin.size() == model.mJoints.size() ? skin[joint]
                                                   : model.mJoints[joint].mRest * model.mJoints[joint].mInverseBind;
    };
    vector<mat4> matrices;
    for ( u32 joint = 0; joint < model.mJoints.size(); ++joint )
        matrices.push_back( matrixOf( joint ) );

    f32 nearest = 1.0f;
    vec3 normal{ 0.0f };
    opt<u32> jointMaybe;
    bool met = false;
    vector<vec3> places;
    vector<u8> placed;
    for ( const ModelMesh& mesh : model.mMeshes )
    {
        if ( mesh.mLods.empty() )
            continue;
        const bool skinned = mesh.mSkin.size() == mesh.mVertices.size() and not matrices.empty();
        places.resize( mesh.mVertices.size() );
        placed.assign( mesh.mVertices.size(), 0 );
        const auto placeOf = [&]( u32 vertex ) {
            if ( not placed[vertex] )
            {
                const vec4 at( mesh.mVertices[vertex].mPosition, 1.0f );
                vec4 posed = skinned ? vec4( 0.0f ) : at;
                if ( skinned )
                    for ( i32 k = 0; k < 4; ++k )
                        if ( const f32 weight = mesh.mSkin[vertex].mWeights[k]; weight > 0.0f )
                            posed += matrices[mesh.mSkin[vertex].mJoints[static_cast<size_t>( k )]] * at * weight;
                places[vertex] = vec3( posed );
                placed[vertex] = 1;
            }
            return places[vertex];
        };
        const vector<u32>& indices = LevelOf( mesh, scale ).mIndices;
        for ( size_t corner = 0; corner + 2 < indices.size(); corner += 3 )
        {
            const array<u32, 3> triangle{ indices[corner], indices[corner + 1], indices[corner + 2] };
            const vec3 a = placeOf( triangle[0] );
            const vec3 b = placeOf( triangle[1] );
            const vec3 c = placeOf( triangle[2] );
            const auto hitMaybe = TryTriangle( start, way, a, b, c );
            if ( not hitMaybe or ( met and hitMaybe->x >= nearest ) )
                continue;
            met = true;
            nearest = hitMaybe->x;
            normal = glm::cross( b - a, c - a );
            jointMaybe.reset();
            if ( not skinned )
                continue;
            // Whose place it is: each corner's joints by how near it is.
            const vec3 near( 1.0f - hitMaybe->y - hitMaybe->z, hitMaybe->y, hitMaybe->z );
            array<pair<u32, f32>, 12> pulls{};
            size_t count = 0;
            for ( i32 at = 0; at < 3; ++at )
                for ( i32 k = 0; k < 4; ++k )
                {
                    const ModelSkinVertex& vertex = mesh.mSkin[triangle[static_cast<size_t>( at )]];
                    const u32 joint = vertex.mJoints[static_cast<size_t>( k )];
                    const auto end = pulls.begin() + static_cast<ptrdiff_t>( count );
                    auto pull = ranges::find( pulls.begin(), end, joint, &pair<u32, f32>::first );
                    if ( pull == end )
                    {
                        *pull = pair<u32, f32>( joint, 0.0f );
                        ++count;
                    }
                    pull->second += near[at] * vertex.mWeights[k];
                }
            jointMaybe = ranges::max_element( pulls, {}, &pair<u32, f32>::second )->first;
        }
    }
    if ( not met )
        return nullopt;

    // A normal goes by the inverse the other way round, so a model wider than
    // it is tall keeps it square to its side; and back at whoever shot.
    if ( glm::dot( normal, way ) > 0.0f )
        normal = -normal;
    ModelHit hit;
    hit.mPoint = glm::mix( from, to, nearest );
    hit.mNormal = glm::normalize( glm::transpose( mat3( toModel ) ) * normal );
    hit.mDistance = glm::length( to - from ) * nearest;
    hit.mJointMaybe = jointMaybe;
    if ( jointMaybe )
    {
        const mat4 pose = matrices[*jointMaybe] * glm::inverse( model.mJoints[*jointMaybe].mInverseBind );
        hit.mOnJoint = vec3( glm::inverse( pose ) * vec4( start + way * nearest, 1.0f ) );
        hit.mOnJointNormal = glm::normalize( glm::transpose( mat3( pose ) ) * normal );
    }
    return hit;
}

opt<ModelHit> TryHitModel( const RenderScene& scene, Entity entity, vec3 from, vec3 to )
{
    const auto item = ranges::find( scene.mItems, entity, &RenderItem::mEntity );
    if ( item == scene.mItems.end() )
        return nullopt;
    const auto modelMaybe = item->mModel.TryGet();
    if ( not modelMaybe )
        return nullopt;
    return TryHitModel( *modelMaybe, span( scene.mSkins ).subspan( item->mSkinFirst, item->mSkinCount ), item->mWorld,
                        from, to );
}
}
