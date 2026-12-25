#include "walk_mesh.hpp"
#include "bubble/core/jobs.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include <DetourCommon.h>
#include <DetourNavMesh.h>
#include <DetourNavMeshBuilder.h>
#include <DetourNavMeshQuery.h>
#include <Recast.h>
#include <cstring>

namespace bubble::navigation
{
namespace
{
// Squares along a tile's side: small enough for one to be made again in a
// step, large enough for paths over few of them.
constexpr i32 cTileCells = 48;
constexpr u32 cMostTiles = 16384;
// Polygons a search looks at; one farther gives up at the nearest it saw.
constexpr i32 cSearchNodes = 16384;
constexpr i32 cPathPolygons = 2048;
constexpr i32 cPathCorners = 512;
constexpr u16 cWalkable = 1;

// Recast's and Detour's objects, each freed by a function of its own.
template <typename T, void ( *Free )( T* )>
struct Freed
{
    void operator()( T* object ) const { Free( object ); }
};
using Heightfield = ScopeWith<rcHeightfield, Freed<rcHeightfield, &rcFreeHeightField>>;
using CompactHeightfield = ScopeWith<rcCompactHeightfield, Freed<rcCompactHeightfield, &rcFreeCompactHeightfield>>;
using ContourSet = ScopeWith<rcContourSet, Freed<rcContourSet, &rcFreeContourSet>>;
using PolyMesh = ScopeWith<rcPolyMesh, Freed<rcPolyMesh, &rcFreePolyMesh>>;
using PolyMeshDetail = ScopeWith<rcPolyMeshDetail, Freed<rcPolyMeshDetail, &rcFreePolyMeshDetail>>;

// How many whole steps cover a length, one no smaller by a rounding error.
i32 CellsOver( f32 length, f32 cell )
{
    return static_cast<i32>( ceil( length / cell - 0.01f ) );
}

i32 CellsWithin( f32 length, f32 cell )
{
    return static_cast<i32>( floor( length / cell + 0.01f ) );
}

// Which of the triangles are ground: facing up, and not too steep.
vector<u8> AreasOf( span<const vec3> triangles, f32 maxSlope )
{
    const f32 least = cos( maxSlope ) - 1e-3f;
    vector<u8> areas( triangles.size() / 3, RC_NULL_AREA );
    for ( size_t at = 0; at < areas.size(); ++at )
    {
        const vec3 a = triangles[at * 3];
        const vec3 normal = glm::cross( triangles[at * 3 + 1] - a, triangles[at * 3 + 2] - a );
        const f32 length = glm::length( normal );
        if ( length > 0.0f and normal.y > 0.0f and normal.y / length >= least )
            areas[at] = RC_WALKABLE_AREA;
    }
    return areas;
}

bool Overlap( vec3 min, vec3 max, vec3 otherMin, vec3 otherMax )
{
    return min.x <= otherMax.x and max.x >= otherMin.x and min.y <= otherMax.y and max.y >= otherMin.y and
           min.z <= otherMax.z and max.z >= otherMin.z;
}

// A solid into the field, filled: its surface drawn into a field of its own,
// then each column of it from its lowest to its highest. Drawn as it is, a
// box would be a room with a floor.
void FillSolid( rcContext& context,
                rcHeightfield& field,
                const NavSource& source,
                const WalkSettings& settings,
                i32 climb )
{
    const vec3 origin( field.bmin[0], field.bmin[1], field.bmin[2] );
    const auto column = [&]( f32 at, f32 from, i32 most ) {
        return static_cast<i32>( clamp( floor( ( at - from ) / field.cs ), 0.0f, static_cast<f32>( most ) ) );
    };
    const i32 firstX = column( source.mMin.x, origin.x, field.width - 1 );
    const i32 firstZ = column( source.mMin.z, origin.z, field.height - 1 );
    const i32 countX = column( source.mMax.x, origin.x, field.width - 1 ) - firstX + 1;
    const i32 countZ = column( source.mMax.z, origin.z, field.height - 1 ) - firstZ + 1;
    const i32 firstY = static_cast<i32>( floor( ( source.mMin.y - origin.y ) / field.ch ) );
    const vec3 lowest = origin + vec3( static_cast<f32>( firstX ) * field.cs, static_cast<f32>( firstY ) * field.ch,
                                       static_cast<f32>( firstZ ) * field.cs );
    const vec3 highest( lowest.x + static_cast<f32>( countX ) * field.cs, source.mMax.y + field.ch,
                        lowest.z + static_cast<f32>( countZ ) * field.cs );
    const Heightfield own( rcAllocHeightfield() );
    if ( not rcCreateHeightfield( &context, *own, countX, countZ, &lowest.x, &highest.x, field.cs, field.ch ) )
        return;
    const vector<u8> areas = AreasOf( source.mTriangles, settings.mMaxSlope );
    rcRasterizeTriangles( &context, &source.mTriangles.front().x, areas.data(), static_cast<i32>( areas.size() ), *own,
                          climb );

    const i32 top = CellsWithin( field.bmax[1] - field.bmin[1], field.ch );
    for ( i32 z = 0; z < countZ; ++z )
        for ( i32 x = 0; x < countX; ++x )
        {
            OptRef<const rcSpan> lowestMaybe;
            OptRef<const rcSpan> highestMaybe;
            for ( const rcSpan* at = own->spans[x + z * countX]; at != nullptr; at = at->next )
            {
                if ( not lowestMaybe )
                    lowestMaybe = *at;
                highestMaybe = *at;
            }
            if ( not lowestMaybe )
                continue;
            const i32 low = static_cast<i32>( lowestMaybe->smin ) + firstY;
            const i32 high = static_cast<i32>( highestMaybe->smax ) + firstY;
            if ( high <= 0 or low >= top )
                continue;
            // One that goes on over the field's top has no top to stand on.
            const u8 area = high > top ? static_cast<u8>( RC_NULL_AREA ) : static_cast<u8>( highestMaybe->area );
            rcAddSpan( &context, field, firstX + x, firstZ + z, static_cast<u16>( max( low, 0 ) ),
                       static_cast<u16>( min( high, top ) ), area, climb );
        }
}
}

void WalkMesh::DetourMesh::operator()( dtNavMesh* mesh ) const
{
    dtFreeNavMesh( mesh );
}

void WalkMesh::DetourMesh::operator()( dtNavMeshQuery* query ) const
{
    dtFreeNavMeshQuery( query );
}

expected<Scope<WalkMesh>, string> WalkMesh::TryCreate( WalkSettings settings )
{
    if ( settings.mRadius < 0.0f or settings.mStepHeight < 0.0f )
        return unexpected( "radius and step_height: 0 or more"s );
    if ( not( settings.mHeight > 0.0f ) )
        return unexpected( "height: above 0"s );
    if ( not( settings.mCell >= 0.02f ) )
        return unexpected( "cell: 0.02 or more"s );
    const vec3 size = settings.mMax - settings.mMin;
    if ( not( min( { size.x, size.y, size.z } ) > 0.0f ) )
        return unexpected( "size: every side above 0"s );
    const f64 tile = static_cast<f64>( settings.mCell ) * cTileCells;
    const f64 tiles = ceil( size.x / tile ) * ceil( size.z / tile );
    if ( tiles > cMostTiles )
        return unexpected( format( "{:.0f} x {:.0f} m by squares of {} m is {:.0f} tiles, more than {}: make size "
                                   "smaller or cell larger",
                                   size.x, size.z, settings.mCell, tiles, cMostTiles ) );
    return Scope<WalkMesh>( new WalkMesh( std::move( settings ) ) );
}

WalkMesh::WalkMesh( WalkSettings settings ) : mSettings( std::move( settings ) )
{
    const vec3 size = mSettings.mMax - mSettings.mMin;
    mTilesX = max( static_cast<u32>( CellsOver( size.x, TileSize() ) ), 1u );
    mTilesZ = max( static_cast<u32>( CellsOver( size.z, TileSize() ) ), 1u );
    mTiles.resize( static_cast<size_t>( mTilesX ) * mTilesZ );
    mDirty.assign( mTiles.size(), true );
}

WalkMesh::~WalkMesh() = default;

f32 WalkMesh::TileSize() const
{
    return static_cast<f32>( cTileCells ) * mSettings.mCell;
}

bool WalkMesh::Contains( vec3 point ) const
{
    return Overlap( point, point, mSettings.mMin, mSettings.mMax );
}

bool WalkMesh::Reaches( vec3 point ) const
{
    return Overlap( point - Reach(), point + Reach(), mSettings.mMin, mSettings.mMax );
}

void WalkMesh::MarkDirty( vec3 min, vec3 max )
{
    // A tile is made with a border of what is round it.
    const f32 border = static_cast<f32>( CellsOver( mSettings.mRadius, mSettings.mCell ) + 4 ) * mSettings.mCell;
    if ( not Overlap( min - border, max + border, mSettings.mMin, mSettings.mMax ) )
        return;
    const auto tile = [&]( f32 at, f32 from, u32 count ) {
        return static_cast<u32>( clamp( floor( ( at - from ) / TileSize() ), 0.0f, static_cast<f32>( count - 1 ) ) );
    };
    const u32 lastX = tile( max.x + border, mSettings.mMin.x, mTilesX );
    const u32 lastZ = tile( max.z + border, mSettings.mMin.z, mTilesZ );
    for ( u32 z = tile( min.z - border, mSettings.mMin.z, mTilesZ ); z <= lastZ; ++z )
        for ( u32 x = tile( min.x - border, mSettings.mMin.x, mTilesX ); x <= lastX; ++x )
            mDirty[x + z * mTilesX] = true;
}

bool WalkMesh::Build( span<const Ref<const NavSource>> sources, Jobs& jobs )
{
    vector<u32> dirty;
    for ( u32 at = 0; at < mDirty.size(); ++at )
        if ( mDirty[at] )
            dirty.push_back( at );
    if ( dirty.empty() )
        return false;
    BUBBLE_PROFILE_ZONE_NAMED( "Navmesh" );
    vector<Ref<const NavSource>> own;
    for ( const Ref<const NavSource>& source : sources )
        if ( not source->mTriangles.empty() and not ranges::contains( mSettings.mIgnores, source->mKey.mLayer ) )
            own.push_back( source );
    jobs.ParallelFor( static_cast<u32>( dirty.size() ), 1, [&]( u32 begin, u32 end ) {
        for ( u32 at = begin; at < end; ++at )
            mTiles[dirty[at]] = BuildTile( dirty[at], own );
    } );
    mDirty.assign( mDirty.size(), false );
    Assemble();
    mBuilt = true;
    return true;
}

vector<u8> WalkMesh::BuildTile( u32 at, span<const Ref<const NavSource>> sources ) const
{
    const f32 cell = mSettings.mCell;
    const f32 step = cell * 0.5f;
    const i32 radius = CellsOver( mSettings.mRadius, cell );
    const i32 height = max( CellsOver( mSettings.mHeight, step ), 3 );
    const i32 climb = CellsWithin( mSettings.mStepHeight, step );
    const i32 border = radius + 3;
    const i32 side = cTileCells + border * 2;
    const i32 tileX = static_cast<i32>( at % mTilesX );
    const i32 tileZ = static_cast<i32>( at / mTilesX );

    vec3 lowest = mSettings.mMin + vec3( static_cast<f32>( tileX ), 0.0f, static_cast<f32>( tileZ ) ) * TileSize();
    vec3 highest( lowest.x + TileSize(), mSettings.mMax.y, lowest.z + TileSize() );
    const vec3 margin = vec3( 1.0f, 0.0f, 1.0f ) * ( static_cast<f32>( border ) * cell );
    lowest -= margin;
    highest += margin;

    vector<Ref<const NavSource>> over;
    for ( const Ref<const NavSource>& source : sources )
        if ( Overlap( source->mMin, source->mMax, lowest, highest ) )
            over.push_back( source );
    if ( over.empty() )
        return {};

    // No log and no timers: it only counts what it is told.
    rcContext context( false );
    const Heightfield field( rcAllocHeightfield() );
    if ( not rcCreateHeightfield( &context, *field, side, side, &lowest.x, &highest.x, cell, step ) )
        return {};
    vector<vec3> triangles;
    for ( const Ref<const NavSource>& source : over )
    {
        if ( source->mSolid )
        {
            FillSolid( context, *field, *source, mSettings, climb );
            continue;
        }
        for ( size_t corner = 0; corner + 2 < source->mTriangles.size(); corner += 3 )
        {
            const vec3 a = source->mTriangles[corner];
            const vec3 b = source->mTriangles[corner + 1];
            const vec3 c = source->mTriangles[corner + 2];
            if ( Overlap( glm::min( a, glm::min( b, c ) ), glm::max( a, glm::max( b, c ) ), lowest, highest ) )
                triangles.insert( triangles.end(), { a, b, c } );
        }
    }
    if ( not triangles.empty() )
    {
        const vector<u8> areas = AreasOf( triangles, mSettings.mMaxSlope );
        rcRasterizeTriangles( &context, &triangles.front().x, areas.data(), static_cast<i32>( areas.size() ), *field,
                              climb );
    }

    rcFilterLowHangingWalkableObstacles( &context, climb, *field );
    rcFilterLedgeSpans( &context, height, climb, *field );
    rcFilterWalkableLowHeightSpans( &context, height, *field );

    const CompactHeightfield compact( rcAllocCompactHeightfield() );
    if ( not rcBuildCompactHeightfield( &context, height, climb, *field, *compact ) or
         not rcErodeWalkableArea( &context, radius, *compact ) )
        return {};
    // The last tiles reach past the box: no ground there.
    for ( i32 z = 0; z < compact->height; ++z )
        for ( i32 x = 0; x < compact->width; ++x )
            if ( lowest.x + ( static_cast<f32>( x ) + 0.5f ) * cell > mSettings.mMax.x or
                 lowest.z + ( static_cast<f32>( z ) + 0.5f ) * cell > mSettings.mMax.z )
            {
                const rcCompactCell& column = compact->cells[x + z * compact->width];
                for ( u32 span = column.index; span < column.index + column.count; ++span )
                    compact->areas[span] = RC_NULL_AREA;
            }
    if ( not rcBuildDistanceField( &context, *compact ) or not rcBuildRegions( &context, *compact, border, 16, 400 ) )
        return {};
    const ContourSet contours( rcAllocContourSet() );
    if ( not rcBuildContours( &context, *compact, 1.3f, static_cast<i32>( 12.0f / cell ), *contours ) or
         contours->nconts == 0 )
        return {};
    const PolyMesh polygons( rcAllocPolyMesh() );
    const PolyMeshDetail detail( rcAllocPolyMeshDetail() );
    if ( not rcBuildPolyMesh( &context, *contours, DT_VERTS_PER_POLYGON, *polygons ) or polygons->npolys == 0 or
         not rcBuildPolyMeshDetail( &context, *polygons, *compact, cell * 6.0f, step, *detail ) )
        return {};
    for ( i32 polygon = 0; polygon < polygons->npolys; ++polygon )
        polygons->flags[polygon] = cWalkable;

    dtNavMeshCreateParams params{};
    params.verts = polygons->verts;
    params.vertCount = polygons->nverts;
    params.polys = polygons->polys;
    params.polyAreas = polygons->areas;
    params.polyFlags = polygons->flags;
    params.polyCount = polygons->npolys;
    params.nvp = polygons->nvp;
    params.detailMeshes = detail->meshes;
    params.detailVerts = detail->verts;
    params.detailVertsCount = detail->nverts;
    params.detailTris = detail->tris;
    params.detailTriCount = detail->ntris;
    params.walkableHeight = mSettings.mHeight;
    params.walkableRadius = mSettings.mRadius;
    params.walkableClimb = mSettings.mStepHeight;
    params.tileX = tileX;
    params.tileY = tileZ;
    dtVcopy( params.bmin, polygons->bmin );
    dtVcopy( params.bmax, polygons->bmax );
    params.cs = cell;
    params.ch = step;
    params.buildBvTree = true;
    unsigned char* data = nullptr;
    i32 size = 0;
    if ( not dtCreateNavMeshData( &params, &data, &size ) )
        return {};
    vector<u8> tile( data, data + size );
    dtFree( data );
    return tile;
}

// All the tiles anew, in order, rather than the changed ones alone into the
// mesh there is: Detour's links and searches then follow from the tiles
// alone, and a world restored from a snapshot finds the very same paths.
void WalkMesh::Assemble()
{
    dtNavMeshParams params{};
    dtVcopy( params.orig, &mSettings.mMin.x );
    params.tileWidth = TileSize();
    params.tileHeight = TileSize();
    params.maxTiles = static_cast<i32>( mTiles.size() );
    params.maxPolys = 1 << 16;
    mQuery.reset();
    mMesh.reset( dtAllocNavMesh() );
    if ( dtStatusFailed( mMesh->init( &params ) ) )
        throw logic_error( "WalkMesh: Detour refused the mesh's size" );
    for ( const vector<u8>& tile : mTiles )
    {
        if ( tile.empty() )
            continue;
        auto* data = static_cast<unsigned char*>( dtAlloc( tile.size(), DT_ALLOC_PERM ) );
        std::memcpy( data, tile.data(), tile.size() );
        if ( dtStatusFailed( mMesh->addTile( data, static_cast<i32>( tile.size() ), DT_TILE_FREE_DATA, 0, nullptr ) ) )
        {
            dtFree( data );
            LogError( "navmesh: a tile was not taken: there is no ground there" );
        }
    }
    mQuery.reset( dtAllocNavMeshQuery() );
    if ( dtStatusFailed( mQuery->init( mMesh.get(), cSearchNodes ) ) )
        throw logic_error( "WalkMesh: Detour refused the mesh to search" );
}

namespace
{
struct Place
{
    dtPolyRef mPolygon = 0;
    vec3 mPoint{ 0.0f };
};

opt<Place> TryPlace( const dtNavMeshQuery& query, vec3 point, vec3 reach )
{
    const dtQueryFilter filter;
    Place place;
    if ( dtStatusFailed( query.findNearestPoly( &point.x, &reach.x, &filter, &place.mPolygon, &place.mPoint.x ) ) or
         place.mPolygon == 0 )
        return nullopt;
    // Detour looks in a box and may answer with a place outside it.
    const vec3 apart = glm::abs( place.mPoint - point );
    if ( apart.x > reach.x + 0.01f or apart.y > reach.y + 0.01f or apart.z > reach.z + 0.01f )
        return nullopt;
    return place;
}
}

vec3 WalkMesh::Reach() const
{
    const f32 side = max( mSettings.mRadius * 2.0f, 0.5f );
    return { side, mSettings.mHeight, side };
}

opt<vec3> WalkMesh::TryNearest( vec3 point, f32 reach, f32 height ) const
{
    if ( not mQuery )
        return nullopt;
    const auto placeMaybe = TryPlace( *mQuery, point, vec3( reach, height, reach ) );
    return placeMaybe ? opt<vec3>( placeMaybe->mPoint ) : nullopt;
}

opt<NavPath> WalkMesh::TryFindPath( vec3 from, vec3 to ) const
{
    if ( not mQuery )
        return nullopt;
    BUBBLE_PROFILE_ZONE_NAMED( "Navmesh path" );
    const auto startMaybe = TryPlace( *mQuery, from, Reach() );
    const auto endMaybe = TryPlace( *mQuery, to, Reach() );
    if ( not startMaybe or not endMaybe )
        return nullopt;
    const dtQueryFilter filter;
    vector<dtPolyRef> polygons( cPathPolygons );
    i32 count = 0;
    const dtStatus status = mQuery->findPath( startMaybe->mPolygon, endMaybe->mPolygon, &startMaybe->mPoint.x,
                                              &endMaybe->mPoint.x, &filter, polygons.data(), &count, cPathPolygons );
    if ( dtStatusFailed( status ) or count == 0 )
        return nullopt;
    NavPath path;
    path.mWhole = polygons[static_cast<size_t>( count ) - 1] == endMaybe->mPolygon;
    vec3 end = endMaybe->mPoint;
    if ( not path.mWhole )
        mQuery->closestPointOnPoly( polygons[static_cast<size_t>( count ) - 1], &endMaybe->mPoint.x, &end.x, nullptr );
    path.mPoints.resize( cPathCorners );
    i32 corners = 0;
    if ( dtStatusFailed( mQuery->findStraightPath( &startMaybe->mPoint.x, &end.x, polygons.data(), count,
                                                   &path.mPoints.front().x, nullptr, nullptr, &corners,
                                                   cPathCorners ) ) )
        return nullopt;
    path.mPoints.resize( static_cast<size_t>( corners ) );
    // One already there gets both ends all the same.
    if ( path.mPoints.size() == 1 )
        path.mPoints.push_back( path.mPoints.front() );
    return path;
}

bool WalkMesh::Clear( vec3 from, vec3 to, f32 slack ) const
{
    if ( not mQuery )
        return false;
    const auto startMaybe = TryPlace( *mQuery, from, Reach() );
    if ( not startMaybe )
        return false;
    const dtQueryFilter filter;
    dtRaycastHit hit{};
    if ( dtStatusFailed( mQuery->raycast( startMaybe->mPolygon, &startMaybe->mPoint.x, &to.x, &filter, 0, &hit ) ) )
        return false;
    // Past 1, it met nothing.
    if ( hit.t > 1.0f )
        return true;
    const vec3 missing = ( to - startMaybe->mPoint ) * ( 1.0f - hit.t );
    return glm::length( vec2( missing.x, missing.z ) ) <= slack;
}

opt<vec3> WalkMesh::TryMove( vec3 from, vec3 to ) const
{
    if ( not mQuery )
        return nullopt;
    const auto startMaybe = TryPlace( *mQuery, from, Reach() );
    if ( not startMaybe )
        return nullopt;
    const dtQueryFilter filter;
    array<dtPolyRef, 32> visited{};
    i32 count = 0;
    vec3 moved = startMaybe->mPoint;
    if ( dtStatusFailed( mQuery->moveAlongSurface( startMaybe->mPolygon, &startMaybe->mPoint.x, &to.x, &filter,
                                                   &moved.x, visited.data(), &count,
                                                   static_cast<i32>( visited.size() ) ) ) or
         count == 0 )
        return nullopt;
    f32 height = moved.y;
    if ( dtStatusSucceed( mQuery->getPolyHeight( visited[static_cast<size_t>( count ) - 1], &moved.x, &height ) ) )
        moved.y = height;
    return moved;
}

vector<NavEdge> WalkMesh::WallsNear( vec3 point, f32 radius ) const
{
    vector<NavEdge> walls;
    if ( not mQuery )
        return walls;
    const auto placeMaybe = TryPlace( *mQuery, point, Reach() );
    if ( not placeMaybe )
        return walls;
    const dtQueryFilter filter;
    array<dtPolyRef, 16> near{};
    i32 count = 0;
    mQuery->findLocalNeighbourhood( placeMaybe->mPolygon, &placeMaybe->mPoint.x, radius, &filter, near.data(), nullptr,
                                    &count, static_cast<i32>( near.size() ) );
    constexpr i32 cMostEdges = DT_VERTS_PER_POLYGON * 3;
    array<f32, static_cast<size_t>( cMostEdges ) * 6> edges{};
    for ( i32 polygon = 0; polygon < count; ++polygon )
    {
        i32 found = 0;
        mQuery->getPolyWallSegments( near[static_cast<size_t>( polygon )], &filter, edges.data(), nullptr, &found,
                                     cMostEdges );
        for ( size_t edge = 0; edge < static_cast<size_t>( found ); ++edge )
        {
            const size_t at = edge * 6;
            const vec3 from( edges[at], edges[at + 1], edges[at + 2] );
            const vec3 to( edges[at + 3], edges[at + 4], edges[at + 5] );
            f32 along = 0;
            if ( dtDistancePtSegSqr2D( &point.x, &from.x, &to.x, along ) <= radius * radius )
                walls.push_back( NavEdge{ .mFrom = from, .mTo = to, .mBorder = true } );
        }
    }
    return walls;
}

vector<NavEdge> WalkMesh::Edges() const
{
    vector<NavEdge> edges;
    if ( not mMesh )
        return edges;
    const dtNavMesh& mesh = *mMesh;
    for ( i32 at = 0; at < mesh.getMaxTiles(); ++at )
    {
        const dtMeshTile* tile = mesh.getTile( at );
        if ( tile->header == nullptr )
            continue;
        const auto vertex = [&]( u16 which ) {
            const f32* corner = &tile->verts[static_cast<size_t>( which ) * 3];
            return vec3( corner[0], corner[1], corner[2] );
        };
        for ( i32 which = 0; which < tile->header->polyCount; ++which )
        {
            const dtPoly& polygon = tile->polys[which];
            for ( u32 corner = 0; corner < polygon.vertCount; ++corner )
            {
                // An edge two polygons share is told by the first of them;
                // one between tiles, by both.
                const u16 beyond = polygon.neis[corner];
                const bool between = ( beyond & DT_EXT_LINK ) != 0;
                if ( beyond != 0 and not between and static_cast<i32>( beyond ) - 1 < which )
                    continue;
                bool border = beyond == 0;
                if ( between )
                {
                    border = true;
                    for ( u32 link = polygon.firstLink; link != DT_NULL_LINK; link = tile->links[link].next )
                        border = border and tile->links[link].edge != corner;
                }
                edges.push_back( NavEdge{ .mFrom = vertex( polygon.verts[corner] ),
                                          .mTo = vertex( polygon.verts[( corner + 1 ) % polygon.vertCount] ),
                                          .mBorder = border } );
            }
        }
    }
    return edges;
}
}
