#pragma once
#include "bubble/assets/texture_asset.hpp"
#include "bubble/core/color.hpp"
#include "bubble/core/name.hpp"
#include "bubble/core/random.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/scene/entity.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/matrix.hpp"

namespace bubble
{
class AssetRegistry;
class World;

// Small pictures facing the camera, born where the entity is and gone in a
// moment: smoke, sparks, fire, dust. Born along the entity's +Y. For the eye
// alone: they touch nothing, and no save or replay knows of them.
struct Particles
{
    // Whether new ones are born; turned on again, it begins anew. Those
    // alive live on when it is turned off.
    bool mPlaying = true;
    // How many a second, and at once as it begins.
    f32 mRate = 20.0f;
    i32 mBurst = 0;
    // For how many seconds they are born; 0 for ever.
    f32 mDuration = 0.0f;
    // Never more at a time.
    i32 mMost = 500;
    // In seconds, each its own within the spread: a share of it either way.
    f32 mLifetime = 1.5f;
    f32 mLifetimeSpread = 0.3f;

    // Where in the entity's space: "point", "box" or "sphere" of a size.
    Name mShape = Name::Declare( "point" );
    vec3 mShapeSize{ 1.0f, 1.0f, 1.0f };
    // How far from +Y they fly at most, in radians, edited as degrees; half
    // a turn is every way.
    f32 mSpread = 0.35f;
    f32 mSpeed = 2.0f;
    f32 mSpeedSpread = 0.3f;
    // In the world: gravity, wind, hot air rising.
    vec3 mAcceleration{ 0.0f, 0.0f, 0.0f };
    // The share of its speed one loses a second, about.
    f32 mDrag = 0.0f;
    // They move with the entity, rather than being left behind.
    bool mFollow = false;

    // None is a soft round spot. Several pictures in one, in columns and
    // rows from the top left, are played through a life.
    AssetId mTexture = {};
    i32 mColumns = 1;
    i32 mRows = 1;
    // Over a life, in meters.
    f32 mSizeStart = 0.2f;
    f32 mSizeEnd = 0.4f;
    Color mColorStart = {};
    Color mColorEnd{ .mR = 1.0f, .mG = 1.0f, .mB = 1.0f, .mA = 0.0f };
    // The share of a life they appear in.
    f32 mFadeIn = 0.1f;
    f32 mIntensity = 1.0f;
    // Radians a second, edited as degrees, either way; each is born turned
    // its own way unless this is 0.
    f32 mSpin = 0.0f;
    // Drawn out along its flight: this many seconds of it.
    f32 mStretch = 0.0f;
    // Adds its light to what is behind, rather than hiding it: fire.
    bool mGlow = false;
    // The world's lights shine on it, rather than being as bright anywhere.
    bool mLit = false;
};

// The particles of a world's Particles components, living from frame to
// frame: a world's service, the render module's. They go on in a document's
// editing world, one with a duration again and again.
class ParticleWorld
{
public:
    // Both outlive it.
    ParticleWorld( World& world, AssetRegistry& assets ) : mWorld( world ), mAssets( assets ) {}

    // That many born at once, playing or not; an entity with no Particles is
    // a logic_error.
    void Emit( Entity entity, u32 count );
    // How many are alive.
    u32 Count( Entity entity ) const;

    // Once a frame, the world's transforms in place: `dt` seconds go by, and
    // what there is to draw is added to `scene`.
    void Advance( f32 dt, RenderScene& scene );

private:
    struct Particle
    {
        vec3 mPosition{ 0.0f };
        vec3 mVelocity{ 0.0f };
        f32 mAge = 0;
        f32 mLifetime = 1;
        f32 mTurn = 0;
        f32 mSpin = 0;
    };
    struct System
    {
        Random mRandom;
        vector<Particle> mAlive;
        // The part of the next one due.
        f32 mOwed = 0;
        f32 mPlayed = 0;
        bool mBegun = false;
        // Asked for by Emit, born the next frame.
        u32 mAsked = 0;
        opt<vec3> mWasAt;
        AssetId mTextureId;
        AssetRef<TextureAsset> mTexture;
    };

    static Particle Born( System& system, const Particles& particles, const mat4& world );
    void Bear( System& system, const Particles& particles, const mat4& world, f32 dt );
    static void Move( System& system, const Particles& particles, f32 dt );
    static void Show( const System& system,
                      const Particles& particles,
                      const mat4& world,
                      Entity entity,
                      RenderScene& scene );

    World& mWorld;
    AssetRegistry& mAssets;
    hmap<Entity, System> mSystems;
};
}
