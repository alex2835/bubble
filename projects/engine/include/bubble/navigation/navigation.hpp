#pragma once
#include "bubble/core/name.hpp"
#include "bubble/scene/entity.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/math.hpp"
#include "bubble/types/utility.hpp"
#include "bubble/world/module.hpp"

namespace bubble
{
class AssetRegistry;

// A box within which characters find their way: the ground in it that one of
// `radius` and `height` can stand on, found from the colliders that stand
// still - what the level is made of - when the level starts and again where
// one of them changes. Its box lies along the world's axes, about its entity,
// scaled with it. For characters of quite another size, a navmesh of their
// own beside it.
struct Navmesh
{
    vec3 mSize{ 50.0f, 10.0f, 50.0f };
    // Whom it is for: how far from a wall its middle keeps, and the lowest
    // ceiling it goes under.
    f32 mRadius = 0.4f;
    f32 mHeight = 1.8f;
    f32 mMaxSlope = 0.7853982f; // 45°
    f32 mStepHeight = 0.35f;
    // The side of the squares the ground is looked over by.
    f32 mCell = 0.2f;
    // Colliders on these layers (Collision) are not there for it: glass a
    // ghost goes through.
    vector<Name> mIgnores;
};

// Goes where it is told over a navmesh: round walls, round the others that
// do, turning the way it goes. An entity with a character_controller walks by
// it, gravity included; any other is moved by its transform, over the ground.
struct NavAgent
{
    f32 mSpeed = 3.5f;
    f32 mAcceleration = 12.0f;
    // Radians a second; 0 leaves the entity turned as it is.
    f32 mTurnSpeed = 9.424778f; // 540°
    // Its own size, as the others go round it.
    f32 mRadius = 0.4f;
    // How far from its target it has arrived.
    f32 mStopDistance = 0.1f;
    // Whether it goes round others on its way.
    bool mAvoid = true;
    // Off, it finds its way and says how fast it would go - `velocity` -, and
    // a script does the moving.
    bool mMove = true;
};

// On a rigid_body: its colliders are in the way as the level's are while it
// lies still - a door, a crate pushed into a passage -, and not while it
// moves.
struct NavObstacle
{
    // Seconds it lies still before it is in the way.
    f32 mRest = 0.25f;
};

// What an agent is about.
struct NavAgentState
{
    // On its way somewhere.
    bool mMoving = false;
    // Meters along its path to where it goes; 0 when it goes nowhere.
    f32 mRemaining = 0;
    vec3 mVelocity{ 0.0f };
};

// A way over the ground, corner by corner, both ends in it.
struct NavPath
{
    vector<vec3> mPoints;
    // Whether it comes to its target; else it ends as near as there is a way.
    bool mWhole = false;
};

// An edge of a navmesh's polygon, for drawing it.
struct NavEdge
{
    vec3 mFrom{ 0.0f };
    vec3 mTo{ 0.0f };
    // Nothing to walk on past it.
    bool mBorder = false;
};

// A world's navigation as the rest of the engine asks it - a service. What is
// asked before the level's colliders' models are in finds nothing.
class NavigationWorld
{
public:
    virtual ~NavigationWorld() = default;

    // Nothing when either end is on no navmesh.
    virtual opt<NavPath> TryFindPath( vec3 from, vec3 to ) = 0;
    // The nearest place to stand no further than `reach`.
    virtual opt<vec3> TryNearest( vec3 point, f32 reach ) = 0;
    // A place there is a way to from `centre`, at most `radius` from it,
    // drawn from the world's Random.
    virtual opt<vec3> TryRandomPoint( vec3 centre, f32 radius ) = 0;

    // The agent's, false for an entity without one. It is on its way from the
    // next step on, and hears on_arrive once: with true at its target, with
    // false as near as it could come. Told again, it goes where it was told
    // last.
    virtual bool TryGoTo( Entity agent, vec3 target ) = 0;
    virtual bool TryStop( Entity agent ) = 0;
    virtual opt<NavAgentState> TryAgent( Entity agent ) = 0;

    // For drawing: a navmesh's edges, an agent's way ahead from where it is.
    virtual vector<NavEdge> EdgesOf( Entity navmesh ) = 0;
    virtual vector<vec3> WayOf( Entity agent ) = 0;
};

// navmesh, nav_agent and nav_obstacle on Recast and Detour: agents led in
// Phase::Physics, before the physics' step, so it is added before
// PhysicsModule. In the editor a document's navmesh is there to be seen;
// nothing goes over it. A world's snapshot keeps where the agents were going.
ModuleType NavigationModule( AssetRegistry& assets );
}
