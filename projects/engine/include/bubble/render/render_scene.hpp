#pragma once
#include "bubble/assets/asset_registry.hpp"
#include "bubble/assets/material_asset.hpp"
#include "bubble/assets/model_asset.hpp"
#include "bubble/assets/texture_asset.hpp"
#include "bubble/core/color.hpp"
#include "bubble/render/debug_draw.hpp"
#include "bubble/render/scatter.hpp"
#include "bubble/scene/entity.hpp"
#include "bubble/types/matrix.hpp"
#include "bubble/world/module.hpp"

namespace bubble
{
// What a world is seen through. It looks down its entity's -Z, +Y up; its
// field of view is vertical, in radians, edited as degrees.
struct Camera
{
    f32 mFov = 1.0471976f; // 60°
    f32 mNear = 0.1f;
    f32 mFar = 1000.0f;
};

// A light as far as the sun, shining down its entity's -Z.
struct DirectionalLight
{
    Color mColor;
    f32 mIntensity = 2.0f;
    bool mShadows = true;
    // How far from the camera its shadows are drawn, in meters: the nearer
    // the end, the finer they are.
    f32 mShadowDistance = 100.0f;
};

// A light at its entity, fading out by `range`.
struct PointLight
{
    Color mColor;
    f32 mIntensity = 10.0f;
    f32 mRange = 10.0f;
    // Whether what stands in its light casts shadows, but for its own entity's
    // model - the bulb it is in. Drawn for the lamps nearest the camera,
    // each six times: every way around it.
    bool mShadows = false;
    // How much of its light shows in fog that sends on the lamps' (Fog::mLampGlow).
    f32 mFogShare = 1.0f;
};

// A point light in a cone down its entity's -Z: full inside `inner_angle`
// of the axis, fading out by `outer_angle`; radians, edited as degrees.
struct SpotLight
{
    Color mColor;
    f32 mIntensity = 10.0f;
    f32 mRange = 10.0f;
    f32 mInnerAngle = 0.5235988f; // 30°
    f32 mOuterAngle = 0.6981317f; // 40°
    // Whether what stands in its light casts shadows, but for its own entity's
    // model - the bulb it is in. Drawn for the lamps nearest the camera.
    bool mShadows = false;
    // How much of its light shows in fog that sends on the lamps' (Fog::mLampGlow).
    f32 mFogShare = 1.0f;
};

// What is behind everything and lights it from all around: a color overhead,
// one at the horizon, one below it, and the first directional light as the
// sun. Metals reflect it. A world's first is its sky; one with none has the
// renderer's own.
struct Sky
{
    Color mZenith{ .mR = 0.16f, .mG = 0.38f, .mB = 0.76f, .mA = 1.0f };
    Color mHorizon{ .mR = 0.68f, .mG = 0.8f, .mB = 0.92f, .mA = 1.0f };
    Color mGround{ .mR = 0.34f, .mG = 0.33f, .mB = 0.32f, .mA = 1.0f };
    // How bright it is, what it lights with it.
    f32 mIntensity = 1.0f;
    // How much of it lights surfaces and shows in them: less in a level
    // indoors, whose walls do not keep it out.
    f32 mLight = 1.0f;
    // The sun's radius, in radians, edited as degrees; 0 shows none.
    f32 mSunSize = 0.02f;
    // The sky as air the first directional light shines through, in place of
    // the zenith's and the horizon's colors: blue by day, red at the horizon
    // as that light goes down - it reddens itself, and is gone below -, and
    // night after. The ground's color is how much light the ground sends
    // back.
    bool mAtmosphere = false;
    // Dust and drops in that air: 0 none, 1 a clear day, 10 a murky one.
    f32 mHaze = 1.0f;
    // Its color with no sun.
    Color mNight{ .mR = 0.05f, .mG = 0.07f, .mB = 0.14f, .mA = 1.0f };

    friend bool operator==( const Sky&, const Sky& ) = default;
};

// A box the sky's light does not simply fill - a room, a cave -, about its
// entity, turned and scaled with it: as large as the room is between its
// walls, whose outer sides stay in the sky's light. A zone within another
// one, being smaller, has its own way there. The fog within has as much of
// its light as the zone lets in, and the zone's own.
struct SkyZone
{
    vec3 mSize{ 4.0f, 3.0f, 4.0f };
    // How much of the sky's light is let in: 0 none, 1 all of it.
    f32 mLight = 0.0f;
    // Light of the zone's own from all around, so its shade is not black.
    Color mColor{ .mR = 0.2f, .mG = 0.2f, .mB = 0.22f, .mA = 1.0f };
    // How far outside the box, in meters, the sky is back in full: at a
    // door, a window.
    f32 mFade = 0.5f;
};

// Fog over a whole level: the farther a thing is, the more of the fog's
// color it has. As thick as its density says up to its height, thinner over
// it. A world's first counts; one with none is clear.
struct Fog
{
    Color mColor{ .mR = 0.68f, .mG = 0.76f, .mB = 0.84f, .mA = 1.0f };
    // A meter of it hides about this share of what is behind.
    f32 mDensity = 0.02f;
    f32 mHeight = 0.0f;
    // How quickly it thins over its height, a share a meter; 0 does not.
    f32 mFalloff = 0.1f;
    // Meters from the camera without it.
    f32 mStart = 0.0f;
    // How much of it the sky is seen through.
    f32 mSky = 1.0f;
    // How much of its color is the sky's behind it, at the horizon, instead
    // of its own: 1 goes over into any sky, at any hour.
    f32 mFromSky = 0.0f;
    // How much of the sun's light it sends on: brighter, the nearer one looks
    // to the sun. 1 is as in life. What stands in the sun's way leaves its
    // shadow in it, and light through a window is a shaft.
    f32 mSunGlow = 0.0f;
    // The same of the lamps' light: a cone under a spot light, a halo around
    // a point light.
    f32 mLampGlow = 0.0f;
};

// What a world's picture goes through before the screen: a world's first
// counts; one with none shows it as it was drawn.
struct PostProcess
{
    // In stops: each one more is twice as bright.
    f32 mExposure = 0.0f;
    // How bright a glow is around what is brighter than the threshold, 1
    // being white, once exposed.
    f32 mBloom = 0.3f;
    f32 mBloomThreshold = 1.0f;
    f32 mContrast = 1.0f;
    f32 mSaturation = 1.0f;
    // How dark the corners are.
    f32 mVignette = 0.0f;
    // How much corners, creases and the ground under things are darkened,
    // where less of the light from all around gets - 1 as it is, 0 not at
    // all -, and how far apart things darken each other, in meters.
    f32 mAmbientOcclusion = 1.0f;
    f32 mAmbientOcclusionRadius = 1.0f;
};

// A model drawn where its entity is: each of its meshes with the material
// in its slot - a mesh past the list, or with none, in the model's own, as
// its .import names it, or the standard one -, its color times `tint`,
// which changes this one alone and keeps it drawn with the others that
// share its material.
struct Model
{
    AssetId mAsset;
    vector<AssetId> mMaterials;
    Color mTint;
    // Whether it stands in the lights' way: not a lamp's shade, say.
    bool mCastsShadows = true;
    // Whether decals lie on it: not on a cart that rolls over them, say.
    bool mTakesDecals = true;
};

// A material laid over the surfaces in a box about its entity, looking down
// the entity's -Z, as a slide projector does: a stain, a road's marking, a
// bullet's hole. On models alone, what is opaque and has no skin. One with a
// bone_attachment lies on the skin of the model it hangs in instead, and on
// nothing else: a wound, a tattoo, mud - it bends with the skin.
struct Decal
{
    AssetId mMaterial;
    // Across, up, and how deep it reaches, half of it before the entity and
    // half behind.
    vec3 mSize{ 1.0f, 1.0f, 0.5f };
    // The material's color times it, and its opacity.
    Color mTint;
    // A surface turned from it by more has none of it: the sides of what it
    // lies on, where it would be drawn out.
    f32 mAngle = 1.2217305f; // 70°
    // Of two in one place, the greater lies over.
    i32 mOrder = 0;
    // For its material's own WGSL, in.custom there: what differs from decal to
    // decal of one material and changes as it lies.
    vec3 mCustom{ 0.0f };
};

// Grass over its entity's model, whatever that is: a field, a hill. Its
// blades are no model of their own: the renderer works them out as it draws
// them, so a wide field costs what is near the eye. The first Wind of the
// world lays it.
struct Grass
{
    // Blades on a square meter near the eye; farther there are fewer, and
    // wider.
    f32 mDensity = 250.0f;
    // Meters.
    f32 mHeight = 0.6f;
    f32 mWidth = 0.025f;
    // At the tips, and at the ground.
    Color mColor{ .mR = 0.52f, .mG = 0.66f, .mB = 0.24f, .mA = 1.0f };
    Color mRootColor{ .mR = 0.14f, .mG = 0.24f, .mB = 0.08f, .mA = 1.0f };
    // How unlike each other the blades are: their heights, leans, shades.
    f32 mVariation = 1.0f;
    // Meters from the eye it is seen to.
    f32 mDistance = 120.0f;
    // It grows on no steeper ground; radians, edited as degrees.
    f32 mMaxSlope = 0.8726646f; // 50°
    // Over a terrain: where its layer of this number is, from 1; 0 is all of
    // it.
    i32 mLayer = 0;
};

// The wind of a level, blowing down its entity's -Z over the ground, in
// gusts that run along it in waves. A world's first counts; with none, the
// air is still.
struct Wind
{
    // How far it lays the grass: 1 is strong.
    f32 mStrength = 0.5f;
    // Meters a second the gusts go at.
    f32 mSpeed = 7.0f;
    // The share of it that comes in gusts; the rest blows all the time.
    f32 mGusts = 0.75f;
    // Meters from one to the next.
    f32 mGustSize = 14.0f;
};

// Still water - a lake, a pool -: a flat surface about its entity, across its
// X and Z, that ripples in the level's wind. What is under it shows through,
// the deeper the less, and what stands over it is mirrored. A rigid_body
// floats in it by its `buoyancy`; characters ask where it is and swim by
// their scripts (water.hpp). An eye under it sees as far as its clarity lets.
struct Water
{
    // Meters along its X and its Z; its transform's scale is on top of it.
    f32 mWidth = 20.0f;
    f32 mLength = 20.0f;
    // What the light that comes back from its depths looks like.
    Color mColor{ 0.09f, 0.3f, 0.32f };
    // Meters of it next to nothing is seen through.
    f32 mClarity = 5.0f;
    // How rough its ripples are: 0 a mirror, 1 a breeze.
    f32 mWaves = 0.5f;
    // Meters from one to the next, the largest of them.
    f32 mWaveSize = 2.5f;
    // How deep it is where the foam along the shore ends; 0, no foam.
    f32 mFoam = 0.25f;
};

enum class RenderLightKind : u8
{
    Directional,
    Point,
    Spot,
};

// A light as the renderer takes it: in the world, in linear light.
struct RenderLight
{
    RenderLightKind mKind = RenderLightKind::Directional;
    vec3 mPosition{ 0.0f };
    // Where it shines; a point light's is unused.
    vec3 mDirection{ 0.0f, 0.0f, -1.0f };
    // Its color in linear light, times its intensity.
    vec3 mRadiance{ 0.0f };
    f32 mRange = 0;
    // The cosines of a spot light's angles: 1 and -1 for the others, so
    // every light is a spot light the shader need not tell apart.
    f32 mInnerCos = -1;
    f32 mOuterCos = -1;
    bool mShadows = false;
    // A directional light's.
    f32 mShadowDistance = 100.0f;
    // A lamp's.
    f32 mFogShare = 1.0f;
    // Whose it is: its own model casts no shadow in a lamp's light.
    Entity mEntity{};
};

struct RenderCamera
{
    // From the camera's space to the world's.
    mat4 mWorld{ 1.0f };
    f32 mFov = 1.0471976f;
    f32 mNear = 0.1f;
    f32 mFar = 1000.0f;
};

// A camera a world was drawn through, and its picture's width to its height.
struct RenderEye
{
    RenderCamera mCamera;
    f32 mAspect = 1;
};

// The sky as the renderer takes it: in linear light, times its intensity.
struct RenderSky
{
    vec3 mZenith{ 0.0f };
    vec3 mHorizon{ 0.0f };
    vec3 mGround{ 0.0f };
    f32 mLight = 1.0f;
    f32 mSunSize = 0;
    // The air the sun lights, in place of the colors: the zenith's is its
    // night then, the ground's what the ground sends back.
    bool mAtmosphere = false;
    f32 mHaze = 1.0f;
    // The sun's radiance before that air, and how much the sky makes of it.
    vec3 mSunAbove{ 0.0f };
};
// `sunMaybe`: the scene's first directional light, as its component has it.
RenderSky ToRenderSky( const Sky& sky, OptRef<const RenderLight> sunMaybe = nullopt );

// A sky zone as the renderer takes it: its color in linear light.
struct RenderSkyZone
{
    mat4 mWorld{ 1.0f };
    vec3 mSize{ 0.0f };
    f32 mLight = 0;
    vec3 mColor{ 0.0f };
    f32 mFade = 0;
};

// One model to draw. It may be loading still: the renderer draws what has
// come.
struct RenderItem
{
    Entity mEntity;
    AssetRef<ModelAsset> mModel;
    // By mesh; an empty ref is the standard material.
    vector<AssetRef<MaterialAsset>> mMaterials;
    mat4 mWorld{ 1.0f };
    // In linear light.
    vec4 mTint{ 1.0f };
    // Its skin's pose, mSkinCount matrices from mSkinFirst in the scene's
    // mSkins; none drawn at rest.
    u32 mSkinFirst = 0;
    u32 mSkinCount = 0;
    bool mCastsShadows = true;
    bool mTakesDecals = true;
    // Which of its entity's, for one drawn as several: a terrain's pieces.
    u32 mPart = 0;
};

// A decal as the renderer takes it: its tint in linear light.
struct RenderDecal
{
    // The skinned model it lies on, and the joint of that it hangs on: then
    // `mWorld` is where it is in the model's space as the skin was bound.
    // None, it lies on what has no skin.
    struct OnSkin
    {
        Entity mEntity;
        u32 mJoint = 0;
    };
    AssetRef<MaterialAsset> mMaterial;
    mat4 mWorld{ 1.0f };
    opt<OnSkin> mSkinMaybe = {};
    vec3 mSize{ 1.0f };
    vec4 mTint{ 1.0f };
    f32 mAngle = 0;
    i32 mOrder = 0;
    vec3 mCustom{ 0.0f };
};

// A model's grass as the renderer takes it. The model may be loading still.
struct RenderGrass
{
    Entity mEntity;
    AssetRef<ModelAsset> mModel;
    mat4 mWorld{ 1.0f };
    Grass mLook;
};

// A scatter as the renderer takes it.
struct RenderScatter
{
    Entity mEntity;
    Ref<const ScatterLayout> mLayout;
    f32 mDistance = 0;
    bool mCastsShadows = true;
    bool mImpostors = true;
};

// A water as the renderer takes it.
struct RenderWater
{
    mat4 mWorld{ 1.0f };
    vec2 mSize{ 0.0f };
    // In linear light.
    vec3 mColor{ 0.0f };
    f32 mClarity = 1;
    f32 mWaves = 0;
    f32 mWaveSize = 1;
    f32 mFoam = 0;
};

// A ring on a water, spreading from where it was touched.
struct RenderWaterRing
{
    vec3 mPlace{ 0.0f };
    // Seconds.
    f32 mAge = 0;
    f32 mStrength = 0;
};

// The wind as the renderer takes it.
struct RenderWind
{
    // In the world's X and Z, of unit length.
    vec2 mWay{ 1.0f, 0.0f };
    // How far its gusts have gone since the world began, and for how long:
    // a wind that changes goes on from where it was.
    vec2 mTravel{ 0.0f };
    f32 mTime = 0;
    f32 mStrength = 0;
    f32 mGusts = 0;
    f32 mGustSize = 1;
};
// The air's speed at a place, meters a second: its gusts as the shaders have
// them, but straight. For what the CPU blows about - particles, a cloak.
vec3 WindAt( const RenderWind& wind, vec3 place );

// One particle to draw (particles.hpp).
struct RenderParticle
{
    vec3 mPosition{ 0.0f };
    f32 mSize = 0;
    // In linear light.
    vec4 mColor{ 1.0f };
    // Drawn out along this; none, a square turned by mTurn.
    vec3 mStretch{ 0.0f };
    f32 mTurn = 0;
    // Its picture in its texture: the top left, the bottom right.
    vec4 mUv{ 0.0f, 0.0f, 1.0f, 1.0f };
    // Its own right and up in the world, of unit length; of none, it faces
    // the eye.
    vec3 mRight{ 0.0f };
    // How far it has gone to the next picture, whose top left mNextUv is.
    f32 mNext = 0;
    vec3 mUp{ 0.0f };
    // It fades this many meters before what it goes into.
    f32 mSoftness = 0;
    vec2 mNextUv{ 0.0f };
};

// One entity's particles: mCount of the scene's from mFirst.
struct RenderParticleGroup
{
    Entity mEntity;
    // None is a soft round spot.
    AssetRef<TextureAsset> mTexture;
    u32 mFirst = 0;
    u32 mCount = 0;
    bool mGlow = false;
    bool mLit = false;
    // The box they are in, in the world.
    vec3 mMin{ 0.0f };
    vec3 mMax{ 0.0f };
};

// What there is to draw in a world, as the render module gathers it once a
// frame (Phase::Render): no entities to walk, no components - Bevy's
// extract, Unreal's render proxies. A world's service; the renderer draws
// it with one of its cameras, or with the editor's own.
struct RenderScene
{
    vector<RenderItem> mItems;
    vector<RenderDecal> mDecals;
    // The items' skin poses, one after another (SkinPose).
    vector<mat4> mSkins;
    vector<RenderLight> mLights;
    opt<RenderSky> mSkyMaybe;
    vector<RenderSkyZone> mSkyZones;
    opt<Fog> mFogMaybe;
    opt<PostProcess> mPostMaybe;
    vector<RenderGrass> mGrass;
    vector<RenderScatter> mScatters;
    vector<RenderWater> mWaters;
    vector<RenderWaterRing> mWaterRings;
    opt<RenderWind> mWindMaybe;
    vector<RenderParticle> mParticles;
    vector<RenderParticleGroup> mParticleGroups;
    // In the order their components lie; the game looks through the first.
    vector<RenderCamera> mCameras;
    // The world's time in seconds, its fixed steps' and the part of the
    // next one: what a material moves by.
    f32 mTime = 0;
    // What the world's DebugDraw drew this frame.
    vector<DebugLine> mLines;
    // Told back by the renderer, which only reads the rest: who has looked
    // since this was gathered. What is far from them all, or out of sight, the
    // next frame may do with less care - AnimationModule's poses.
    mutable vector<RenderEye> mSeenFrom;
};

// The camera, light, sky and model components, and the RenderScene gathered
// from them, the DebugDraw's lines with them - both the world's services;
// models come from `assets`, which outlives every world.
ModuleType RenderModule( AssetRegistry& assets );
}
