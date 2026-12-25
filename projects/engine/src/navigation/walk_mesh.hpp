#pragma once
#include "bubble/navigation/navigation.hpp"
#include "bubble/types/function.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/types/string.hpp"
#include "nav_geometry.hpp"

class dtNavMesh;
class dtNavMeshQuery;

namespace bubble
{
class Jobs;
}

namespace bubble::navigation
{
// What a walk mesh is made by: a Navmesh, its box in the world.
struct WalkSettings
{
    vec3 mMin{ 0.0f };
    vec3 mMax{ 0.0f };
    f32 mRadius = 0;
    f32 mHeight = 0;
    f32 mMaxSlope = 0;
    f32 mStepHeight = 0;
    f32 mCell = 0;
    vector<Name> mIgnores;

    friend bool operator==( const WalkSettings&, const WalkSettings& ) = default;
};

// The ground characters of one size can stand on, as Detour searches it. In
// square tiles, each made of the colliders over it alone, so a wall that
// moves makes again only the tiles it was and is on.
class WalkMesh
{
public:
    // The error names the setting that cannot be, and what it may be.
    static expected<Scope<WalkMesh>, string> TryCreate( WalkSettings settings );
    ~WalkMesh();
    WalkMesh( const WalkMesh& ) = delete;
    WalkMesh& operator=( const WalkMesh& ) = delete;

    const WalkSettings& Settings() const { return mSettings; }

    // What is between is no more as the tiles have it. A new mesh is all so.
    void MarkDirty( vec3 min, vec3 max );
    // Makes the marked tiles of `sources` - in an order that is the same each
    // time - on Jobs' pool; false when none was marked. How it comes out
    // follows from the sources alone, not from what was built before.
    bool Build( span<const Ref<const NavSource>> sources, Jobs& jobs );
    bool Built() const { return mBuilt; }

    bool Contains( vec3 point ) const;
    // In the box, or no farther out of it than its ground is still looked for:
    // one who walks along its edge is over it by a hair now and then.
    bool Reaches( vec3 point ) const;

    // The nearest place on it within `reach` to the sides and `height` up
    // and down.
    opt<vec3> TryNearest( vec3 point, f32 reach, f32 height ) const;
    // Nothing when either end has no ground near.
    opt<NavPath> TryFindPath( vec3 from, vec3 to ) const;
    // Whether one can go straight from one to the other. `slack`: as near the
    // end as this will do, for a corner lies on the very edge.
    bool Clear( vec3 from, vec3 to, f32 slack ) const;
    // Where one going straight from `from` gets to, sliding along the edges;
    // nothing when `from` is off the mesh.
    opt<vec3> TryMove( vec3 from, vec3 to ) const;
    // The mesh's edges near a place, for keeping off them.
    vector<NavEdge> WallsNear( vec3 point, f32 radius ) const;
    vector<NavEdge> Edges() const;

private:
    explicit WalkMesh( WalkSettings settings );

    // Tile `at`'s data as Detour takes it; empty with nothing to walk on.
    vector<u8> BuildTile( u32 at, span<const Ref<const NavSource>> sources ) const;
    // Detour's mesh of all the tiles.
    void Assemble();
    f32 TileSize() const;
    // How far from its ground one asking may be: a character on a step, in
    // the air of a jump, at a wall's foot.
    vec3 Reach() const;

    struct DetourMesh
    {
        void operator()( dtNavMesh* mesh ) const;
        void operator()( dtNavMeshQuery* query ) const;
    };

    WalkSettings mSettings;
    u32 mTilesX = 0;
    u32 mTilesZ = 0;
    vector<vector<u8>> mTiles;
    vector<bool> mDirty;
    bool mBuilt = false;
    ScopeWith<dtNavMesh, DetourMesh> mMesh;
    ScopeWith<dtNavMeshQuery, DetourMesh> mQuery;
};
}
