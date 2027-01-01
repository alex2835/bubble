#include "bubble/animation/animation.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/atmosphere.hpp"
#include "bubble/render/model_ray.hpp"
#include "bubble/render/particles.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/render/terrain.hpp"
#include "bubble/render/water.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scripts/script_api.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
namespace
{
// A Model's assets, loading or loaded: built from the component, never
// saved.
struct ModelRuntime
{
    AssetRef<ModelAsset> mModel;
    // By mesh: what the component chose, and the model's own where it chose
    // none.
    vector<AssetRef<MaterialAsset>> mMaterials;
    // The version of the model its own materials were taken from.
    opt<u32> mTakenMaybe = {};
};

// The same of a Decal.
struct DecalRuntime
{
    AssetRef<MaterialAsset> mMaterial;
};

class Render final : public Module
{
public:
    Render( World& world, AssetRegistry& assets ) : mWorld( world ), mAssets( assets ), mParticles( world, assets )
    {
        world.OnAdded<Model>( [this]( Entity entity ) { Build( entity ); } );
        world.OnChanged<Model>( "asset"_n, [this]( Entity entity ) { Build( entity ); } );
        world.OnChanged<Model>( "materials"_n, [this]( Entity entity ) { Build( entity ); } );
        world.OnRemoved<Model>( [this]( Entity entity ) { mWorld.GetScene().Remove<ModelRuntime>( entity ); } );
        world.OnAdded<Decal>( [this]( Entity entity ) { BuildDecal( entity ); } );
        world.OnChanged<Decal>( "material"_n, [this]( Entity entity ) { BuildDecal( entity ); } );
        world.OnRemoved<Decal>( [this]( Entity entity ) { mWorld.GetScene().Remove<DecalRuntime>( entity ); } );
        world.AddStep( Phase::Render, [this]( f32 dt ) {
            Gather();
            BlowWind( dt );
            mParticles.Advance( dt, mScene );
            mRings.Advance( dt, mScene );
        } );
        world.GetServices().Add( mScene );
        world.GetServices().Add( mDebug );
        world.GetServices().Add( mParticles );
        world.GetServices().Add( mRings );
    }

private:
    void Build( Entity entity )
    {
        Scene& scene = mWorld.GetScene();
        const Model& model = scene.Get<Model>( entity );
        // None chosen yet - a model just added in the editor - draws nothing,
        // and an empty slot draws the model's own material, once it is in.
        ModelRuntime runtime{ .mModel =
                                  model.mAsset ? mAssets.Load<ModelAsset>( model.mAsset ) : AssetRef<ModelAsset>(),
                              .mMaterials = {} };
        for ( const AssetId& materialId : model.mMaterials )
            runtime.mMaterials.push_back( materialId ? mAssets.Load<MaterialAsset>( materialId )
                                                     : AssetRef<MaterialAsset>() );
        scene.Add<ModelRuntime>( entity, std::move( runtime ) );
    }

    void BuildDecal( Entity entity )
    {
        Scene& scene = mWorld.GetScene();
        const AssetId materialId = scene.Get<Decal>( entity ).mMaterial;
        scene.Add<DecalRuntime>( entity,
                                 DecalRuntime{ .mMaterial = materialId ? mAssets.Load<MaterialAsset>( materialId )
                                                                       : AssetRef<MaterialAsset>() } );
    }

    // One that hangs on a joint of a skinned model lies on that model's skin.
    void LayOnSkin( Entity entity, RenderDecal& decal ) const
    {
        const Scene& scene = mWorld.GetScene();
        const auto attachmentMaybe = scene.TryGet<BoneAttachment>( entity );
        if ( not attachmentMaybe )
            return;
        const Entity wearer = ParentOf( scene, entity );
        const auto runtimeMaybe = scene.TryGet<ModelRuntime>( wearer );
        const auto modelMaybe = runtimeMaybe ? runtimeMaybe->mModel.TryGet() : nullopt;
        if ( not modelMaybe )
            return;
        const vector<ModelJoint>& joints = modelMaybe->mJoints;
        const auto joint = ranges::find( joints, attachmentMaybe->mBone, &ModelJoint::mName );
        if ( joint == joints.end() )
            return;
        const auto transformMaybe = scene.TryGet<Transform>( entity );
        decal.mWorld =
            glm::inverse( joint->mInverseBind ) * ( transformMaybe ? LocalMatrix( *transformMaybe ) : mat4( 1.0f ) );
        decal.mSkinMaybe =
            RenderDecal::OnSkin{ .mEntity = wearer, .mJoint = static_cast<u32>( joint - joints.begin() ) };
    }

    // The model's own materials into the slots the component leaves empty,
    // when the model is in and each time it is made again.
    void TakeOwnMaterials( ModelRuntime& runtime, const Model& chosen )
    {
        const auto modelMaybe = runtime.mModel.TryGet();
        if ( not modelMaybe or runtime.mTakenMaybe == runtime.mModel.Entry().Version() )
            return;
        runtime.mTakenMaybe = runtime.mModel.Entry().Version();
        runtime.mMaterials.resize( max( modelMaybe->mMeshes.size(), chosen.mMaterials.size() ) );
        for ( size_t mesh = 0; mesh < modelMaybe->mMeshes.size(); ++mesh )
        {
            if ( mesh < chosen.mMaterials.size() and chosen.mMaterials[mesh] )
                continue;
            const AssetId& own = modelMaybe->mMeshes[mesh].mMaterialId;
            runtime.mMaterials[mesh] = own ? mAssets.Load<MaterialAsset>( own ) : AssetRef<MaterialAsset>();
        }
    }

    mat4 WorldOf( Entity entity ) const
    {
        const auto worldMaybe = mWorld.GetScene().TryGet<WorldTransform>( entity );
        return worldMaybe ? worldMaybe->mMatrix : mat4( 1.0f );
    }

    static vec3 Radiance( const Color& color, f32 intensity ) { return vec3( ToLinear( color ) ) * intensity; }

    // A lamp whose light nobody could tell from none is not in the picture: a
    // flash that died away and is still there costs each pixel as much as a
    // lamp that shines, and takes its place in the fog.
    static bool Shines( const Color& color, f32 intensity )
    {
        constexpr f32 cUnseen = 1e-4f;
        const vec3 radiance = Radiance( color, intensity );
        return max( radiance.r, max( radiance.g, radiance.b ) ) > cUnseen;
    }

    static vec3 Forward( const mat4& world )
    {
        return glm::normalize( vec3( world * vec4( 0.0f, 0.0f, -1.0f, 0.0f ) ) );
    }

    void Gather()
    {
        BUBBLE_PROFILE_ZONE_NAMED( "Render: gather" );
        Scene& scene = mWorld.GetScene();
        mScene.mSeenFrom.clear();
        mScene.mItems.clear();
        mScene.mDecals.clear();
        mScene.mSkins.clear();
        mScene.mLights.clear();
        mScene.mCameras.clear();
        mScene.mSkyMaybe.reset();
        mScene.mSkyZones.clear();
        mScene.mFogMaybe.reset();
        mScene.mPostMaybe.reset();
        mScene.mGrass.clear();
        mScene.mScatters.clear();
        mScene.mWaters.clear();
        mScene.mParticles.clear();
        mScene.mParticleGroups.clear();
        mScene.mLines = mDebug.Take();
        mScene.mTime = static_cast<f32>( static_cast<f64>( mWorld.Steps() ) + mWorld.Alpha() ) * mWorld.FixedDt();
        scene.ForEach<ModelRuntime, Model>( [&]( Entity entity, ModelRuntime& runtime, const Model& model ) {
            TakeOwnMaterials( runtime, model );
            RenderItem& item = mScene.mItems.emplace_back( RenderItem{ .mEntity = entity,
                                                                       .mModel = runtime.mModel,
                                                                       .mMaterials = runtime.mMaterials,
                                                                       .mWorld = WorldOf( entity ),
                                                                       .mTint = ToLinear( model.mTint ),
                                                                       .mSkinFirst = 0,
                                                                       .mSkinCount = 0,
                                                                       .mCastsShadows = model.mCastsShadows,
                                                                       .mTakesDecals = model.mTakesDecals } );
            if ( const auto skinMaybe = scene.TryGet<SkinPose>( entity ) )
            {
                item.mSkinFirst = static_cast<u32>( mScene.mSkins.size() );
                item.mSkinCount = static_cast<u32>( skinMaybe->mMatrices.size() );
                mScene.mSkins.insert( mScene.mSkins.end(), skinMaybe->mMatrices.begin(), skinMaybe->mMatrices.end() );
            }
        } );
        scene.ForEach<TerrainRuntime, Terrain>(
            [&]( Entity entity, const TerrainRuntime& runtime, const Terrain& terrain ) {
                if ( not runtime.mMaterial )
                    return;
                const mat4 world = WorldOf( entity );
                const vector<AssetRef<ModelAsset>>& pieces = runtime.mModels->Pieces();
                for ( u32 piece = 0; piece < pieces.size(); ++piece )
                    mScene.mItems.push_back( RenderItem{ .mEntity = entity,
                                                         .mModel = pieces[piece],
                                                         .mMaterials = { runtime.mMaterial },
                                                         .mWorld = world,
                                                         .mCastsShadows = terrain.mCastsShadows,
                                                         .mPart = piece } );
            } );
        scene.ForEach<DecalRuntime, Decal>( [&]( Entity entity, const DecalRuntime& runtime, const Decal& decal ) {
            // With no material chosen yet there is nothing to lay.
            if ( not runtime.mMaterial )
                return;
            RenderDecal& laid = mScene.mDecals.emplace_back( RenderDecal{ .mMaterial = runtime.mMaterial,
                                                                          .mWorld = WorldOf( entity ),
                                                                          .mSize = decal.mSize,
                                                                          .mTint = ToLinear( decal.mTint ),
                                                                          .mAngle = decal.mAngle,
                                                                          .mOrder = decal.mOrder,
                                                                          .mCustom = decal.mCustom } );
            LayOnSkin( entity, laid );
        } );
        scene.ForEach<Water>( [&]( Entity entity, const Water& water ) {
            mScene.mWaters.push_back(
                RenderWater{ .mWorld = WorldOf( entity ),
                             .mSize = vec2( max( water.mWidth, 0.0f ), max( water.mLength, 0.0f ) ),
                             .mColor = vec3( ToLinear( water.mColor ) ),
                             .mClarity = max( water.mClarity, 0.01f ),
                             .mWaves = max( water.mWaves, 0.0f ),
                             .mWaveSize = max( water.mWaveSize, 0.1f ),
                             .mFoam = max( water.mFoam, 0.0f ) } );
        } );
        scene.ForEach<Scatter>( [&]( Entity entity, const Scatter& scatter ) {
            const auto runtimeMaybe = scene.TryGet<ScatterRuntime>( entity );
            if ( runtimeMaybe and not runtimeMaybe->mLayout->mPlaces.empty() )
                mScene.mScatters.push_back( RenderScatter{ .mEntity = entity,
                                                           .mLayout = runtimeMaybe->mLayout,
                                                           .mDistance = scatter.mDistance,
                                                           .mCastsShadows = scatter.mCastsShadows,
                                                           .mImpostors = scatter.mImpostors } );
        } );
        scene.ForEach<ModelRuntime, Grass>( [&]( Entity entity, const ModelRuntime& runtime, const Grass& grass ) {
            mScene.mGrass.push_back( RenderGrass{
                .mEntity = entity, .mModel = runtime.mModel, .mWorld = WorldOf( entity ), .mLook = grass } );
        } );
        scene.ForEach<TerrainRuntime, Grass>( [&]( Entity entity, TerrainRuntime& runtime, const Grass& grass ) {
            if ( const AssetRef<ModelAsset> ground = runtime.mModels->Ground( LayerOf( grass.mLayer ) ) )
                mScene.mGrass.push_back(
                    RenderGrass{ .mEntity = entity, .mModel = ground, .mWorld = WorldOf( entity ), .mLook = grass } );
        } );
        scene.ForEach<DirectionalLight>( [&]( Entity entity, const DirectionalLight& light ) {
            const mat4 world = WorldOf( entity );
            mScene.mLights.push_back( RenderLight{ .mKind = RenderLightKind::Directional,
                                                   .mPosition = vec3( world[3] ),
                                                   .mDirection = Forward( world ),
                                                   .mRadiance = Radiance( light.mColor, light.mIntensity ),
                                                   .mRange = 0,
                                                   .mInnerCos = -1,
                                                   .mOuterCos = -1,
                                                   .mShadows = light.mShadows,
                                                   .mShadowDistance = light.mShadowDistance,
                                                   .mEntity = entity } );
        } );
        scene.ForEach<PointLight>( [&]( Entity entity, const PointLight& light ) {
            if ( not Shines( light.mColor, light.mIntensity ) )
                return;
            const mat4 world = WorldOf( entity );
            mScene.mLights.push_back( RenderLight{ .mKind = RenderLightKind::Point,
                                                   .mPosition = vec3( world[3] ),
                                                   .mDirection = Forward( world ),
                                                   .mRadiance = Radiance( light.mColor, light.mIntensity ),
                                                   .mRange = light.mRange,
                                                   .mInnerCos = -1,
                                                   .mOuterCos = -1,
                                                   .mShadows = light.mShadows,
                                                   .mFogShare = max( light.mFogShare, 0.0f ),
                                                   .mEntity = entity } );
        } );
        scene.ForEach<SpotLight>( [&]( Entity entity, const SpotLight& light ) {
            if ( not Shines( light.mColor, light.mIntensity ) )
                return;
            const mat4 world = WorldOf( entity );
            mScene.mLights.push_back( RenderLight{ .mKind = RenderLightKind::Spot,
                                                   .mPosition = vec3( world[3] ),
                                                   .mDirection = Forward( world ),
                                                   .mRadiance = Radiance( light.mColor, light.mIntensity ),
                                                   .mRange = light.mRange,
                                                   .mInnerCos = cos( light.mInnerAngle ),
                                                   .mOuterCos = cos( light.mOuterAngle ),
                                                   .mShadows = light.mShadows,
                                                   .mFogShare = max( light.mFogShare, 0.0f ),
                                                   .mEntity = entity } );
        } );
        scene.ForEach<Sky>( [&]( Entity, const Sky& sky ) {
            if ( mScene.mSkyMaybe )
                return;
            const auto sun = ranges::find( mScene.mLights, RenderLightKind::Directional, &RenderLight::mKind );
            if ( sun == mScene.mLights.end() )
            {
                mScene.mSkyMaybe = ToRenderSky( sky );
                return;
            }
            mScene.mSkyMaybe = ToRenderSky( sky, *sun );
            // Everything else sees the sun through the air.
            if ( sky.mAtmosphere )
            {
                sun->mRadiance *= SunThroughAir( -sun->mDirection.y, sky.mHaze );
                sun->mShadows = sun->mShadows and sun->mRadiance != vec3( 0.0f );
            }
        } );
        scene.ForEach<Fog>( [&]( Entity, const Fog& fog ) {
            if ( not mScene.mFogMaybe )
                mScene.mFogMaybe = fog;
        } );
        scene.ForEach<PostProcess>( [&]( Entity, const PostProcess& post ) {
            if ( not mScene.mPostMaybe )
                mScene.mPostMaybe = post;
        } );
        scene.ForEach<SkyZone>( [&]( Entity entity, const SkyZone& zone ) {
            mScene.mSkyZones.push_back( RenderSkyZone{ .mWorld = WorldOf( entity ),
                                                       .mSize = zone.mSize,
                                                       .mLight = zone.mLight,
                                                       .mColor = vec3( ToLinear( zone.mColor ) ),
                                                       .mFade = zone.mFade } );
        } );
        scene.ForEach<Camera>( [&]( Entity entity, const Camera& camera ) {
            mScene.mCameras.push_back( RenderCamera{
                .mWorld = WorldOf( entity ), .mFov = camera.mFov, .mNear = camera.mNear, .mFar = camera.mFar } );
        } );
    }

    // By the frames' own time: the grass moves in the editor too, where the
    // world does not.
    void BlowWind( f32 dt )
    {
        mScene.mWindMaybe.reset();
        mWorld.GetScene().ForEach<Wind>( [&]( Entity entity, const Wind& wind ) {
            if ( mScene.mWindMaybe )
                return;
            const vec3 forward = Forward( WorldOf( entity ) );
            // Straight up or down it blows no way over the ground.
            const vec2 way( forward.x, forward.z );
            const f32 length = glm::length( way );
            if ( length < 1e-4f )
                return;
            mWindTime += dt;
            mWindTravel += way / length * wind.mSpeed * dt;
            mScene.mWindMaybe = RenderWind{ .mWay = way / length,
                                            .mTravel = mWindTravel,
                                            .mTime = mWindTime,
                                            .mStrength = max( wind.mStrength, 0.0f ),
                                            .mGusts = clamp( wind.mGusts, 0.0f, 1.0f ),
                                            .mGustSize = max( wind.mGustSize, 0.5f ) };
        } );
    }

    World& mWorld;
    AssetRegistry& mAssets;
    RenderScene mScene;
    vec2 mWindTravel{ 0.0f };
    f32 mWindTime = 0;
    DebugDraw mDebug;
    ParticleWorld mParticles;
    WaterRings mRings;
};

void ScriptsOfRender( ScriptApi& api )
{
    api.ExtendComponent(
        Name::Declare( "particles" ),
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            type.Method( "emit", [&world]( ScriptComponent& self,
                                           u32 count ) { world.Get<ParticleWorld>().Emit( self.mEntity, count ); } )
                .Property( "count", [&world]( ScriptComponent& self ) {
                    return world.Get<ParticleWorld>().Count( self.mEntity );
                } );
        },
        "    function emit(self, count: number): ()\n"
        "    count: number\n" );
    api.ExtendComponent(
        Name::Declare( "model" ),
        []( LuaTypeBuilder<ScriptComponent>& type, World& world ) {
            type.Method( "raycast", [&world, &lua = type.State()]( ScriptComponent& self, vec3 from, vec3 to ) {
                const RenderScene& scene = world.Get<RenderScene>();
                const auto hitMaybe = TryHitModel( scene, self.mEntity, from, to );
                if ( not hitMaybe )
                    return LuaValue();
                LuaTable hit = lua.NewTable();
                hit["point"] = hitMaybe->mPoint;
                hit["normal"] = hitMaybe->mNormal;
                hit["distance"] = static_cast<f64>( hitMaybe->mDistance );
                if ( hitMaybe->mJointMaybe )
                {
                    const auto item = ranges::find( scene.mItems, self.mEntity, &RenderItem::mEntity );
                    hit["bone"] = item->mModel.TryGet()->mJoints[*hitMaybe->mJointMaybe].mName;
                }
                hit["on_bone"] = hitMaybe->mOnJoint;
                hit["on_bone_normal"] = hitMaybe->mOnJointNormal;
                return LuaValue( hit );
            } );
        },
        "    function raycast(self, from: vector, to: vector): { point: vector, normal: vector, distance: number, "
        "bone: string?, on_bone: vector, on_bone_normal: vector }?\n" );
    api.AddGlobals(
        []( LuaState& lua, World& world ) {
            LuaTable water = lua.NewTable();
            water["surface"] = [&world]( vec3 at ) -> opt<f32> {
                const auto surfaceMaybe = TrySurfaceAt( WatersOf( world.GetScene() ), at );
                return surfaceMaybe ? opt<f32>( surfaceMaybe->mHeight ) : nullopt;
            };
            water["ring"] = [&world]( vec3 at, opt<f32> strengthMaybe ) {
                world.Get<WaterRings>().Add( at, strengthMaybe.value_or( 0.3f ) );
            };
            lua.Globals()["water"] = water;
        },
        "declare water: {\n"
        "    surface: (at: vector) -> number?,\n"
        "    ring: (at: vector, strength: number?) -> (),\n"
        "}\n" );
}
}

RenderSky ToRenderSky( const Sky& sky, OptRef<const RenderLight> sunMaybe )
{
    if ( sky.mAtmosphere )
    {
        const vec3 sun = sunMaybe ? sunMaybe->mRadiance * DuskGain( -sunMaybe->mDirection.y ) : vec3( 0.0f );
        return RenderSky{ .mZenith = vec3( ToLinear( sky.mNight ) ) * sky.mIntensity,
                          .mHorizon = vec3( 0.0f ),
                          .mGround = vec3( ToLinear( sky.mGround ) ),
                          .mLight = sky.mLight,
                          .mSunSize = sky.mSunSize,
                          .mAtmosphere = true,
                          .mHaze = max( sky.mHaze, 0.0f ),
                          .mSunAbove = sun * SunAboveAir( sky.mHaze ) * sky.mIntensity };
    }
    return RenderSky{ .mZenith = vec3( ToLinear( sky.mZenith ) ) * sky.mIntensity,
                      .mHorizon = vec3( ToLinear( sky.mHorizon ) ) * sky.mIntensity,
                      .mGround = vec3( ToLinear( sky.mGround ) ) * sky.mIntensity,
                      .mLight = sky.mLight,
                      .mSunSize = sky.mSunSize };
}

ModuleType RenderModule( AssetRegistry& assets )
{
    return ModuleType{
        .mName = "render",
        .mDescribe =
            []( Reflection& reflection, ComponentTypes& componentTypes ) {
                reflection.Type<Camera>( "camera" )
                    .Note( "What the game is seen through: the first one in the level. It looks down -Z" )
                    .Field<&Camera::mFov>( "fov", { .mMin = 1,
                                                    .mMax = 179,
                                                    .mFlags = FieldInfo::Angle,
                                                    .mTooltip = "The angle it sees, bottom to top" } )
                    .Field<&Camera::mNear>( "near", { .mTooltip = "Meters: nothing nearer is drawn" } )
                    .Field<&Camera::mFar>( "far", { .mTooltip = "Meters: nothing farther is drawn" } );
                reflection.Type<DirectionalLight>( "directional_light" )
                    .Note( "A light as far as the sun, shining down -Z; the first one is the sun in the sky" )
                    .Field<&DirectionalLight::mColor>( "color",
                                                       { .mFlags = FieldInfo::Color, .mTooltip = "The light's color" } )
                    .Field<&DirectionalLight::mIntensity>( "intensity", { .mTooltip = "How bright it is" } )
                    .Field<&DirectionalLight::mShadows>(
                        "shadows", { .mTooltip = "The first directional light with it on casts shadows" } )
                    .Field<&DirectionalLight::mShadowDistance>(
                        "shadow_distance", { .mMin = 1,
                                             .mMax = 2000,
                                             .mTooltip = "How far from the camera its shadows are drawn, in meters: "
                                                         "the shorter, the finer they are" } );
                reflection.Type<PointLight>( "point_light" )
                    .Note( "A lamp: light every way from the entity, fading out by its range" )
                    .Field<&PointLight::mColor>( "color",
                                                 { .mFlags = FieldInfo::Color, .mTooltip = "The light's color" } )
                    .Field<&PointLight::mIntensity>( "intensity", { .mTooltip = "How bright it is" } )
                    .Field<&PointLight::mRange>( "range", { .mTooltip = "Meters: how far its light goes" } )
                    .Field<&PointLight::mShadows>( "shadows",
                                                   { .mTooltip = "Not through walls. The dearest of shadows, drawn six "
                                                                 "times: for the 4 lamps nearest the camera" } )
                    .Field<&PointLight::mFogShare>( "fog_share",
                                                    { .mMin = 0,
                                                      .mMax = 10,
                                                      .mTooltip = "How much of its light shows in fog with lamp_glow: "
                                                                  "0 for a lamp that only helps to see" } );
                reflection.Type<SpotLight>( "spot_light" )
                    .Note( "A lamp that shines in a cone down -Z" )
                    .Field<&SpotLight::mColor>( "color",
                                                { .mFlags = FieldInfo::Color, .mTooltip = "The light's color" } )
                    .Field<&SpotLight::mIntensity>( "intensity", { .mTooltip = "How bright it is" } )
                    .Field<&SpotLight::mRange>( "range", { .mTooltip = "Meters: how far its light goes" } )
                    .Field<&SpotLight::mInnerAngle>( "inner_angle", { .mMin = 0,
                                                                      .mMax = 90,
                                                                      .mFlags = FieldInfo::Angle,
                                                                      .mTooltip = "From the axis: full light inside" } )
                    .Field<&SpotLight::mOuterAngle>(
                        "outer_angle",
                        { .mMin = 0,
                          .mMax = 90,
                          .mFlags = FieldInfo::Angle,
                          .mTooltip = "From the axis: no light outside, fading from the inner angle on" } )
                    .Field<&SpotLight::mShadows>(
                        "shadows", { .mTooltip = "Not through walls. Drawn for the 8 lamps nearest the camera" } )
                    .Field<&SpotLight::mFogShare>( "fog_share",
                                                   { .mMin = 0,
                                                     .mMax = 10,
                                                     .mTooltip = "How much of its light shows in fog with lamp_glow: 0 "
                                                                 "for a lamp that only helps to see" } );
                reflection.Type<Sky>( "sky" )
                    .Note( "What is behind everything and lights it from all around; metals reflect it. The level's "
                           "first counts, and with none there is a default one" )
                    .Field<&Sky::mZenith>( "zenith", { .mFlags = FieldInfo::Color, .mTooltip = "Its color overhead" } )
                    .Field<&Sky::mHorizon>( "horizon",
                                            { .mFlags = FieldInfo::Color, .mTooltip = "Its color at the horizon" } )
                    .Field<&Sky::mGround>( "ground",
                                           { .mFlags = FieldInfo::Color,
                                             .mTooltip = "Its color below: what lights surfaces that face down" } )
                    .Field<&Sky::mIntensity>(
                        "intensity", { .mMin = 0, .mMax = 10, .mTooltip = "How bright it is, and its light with it" } )
                    .Field<&Sky::mLight>(
                        "light",
                        { .mMin = 0,
                          .mMax = 4,
                          .mTooltip = "How much of it lights surfaces and shows in them: less for a level indoors" } )
                    .Field<&Sky::mSunSize>( "sun_size", { .mMin = 0,
                                                          .mMax = 45,
                                                          .mFlags = FieldInfo::Angle,
                                                          .mTooltip = "The sun's radius; 0 shows none" } )
                    .Field<&Sky::mAtmosphere>(
                        "atmosphere",
                        { .mTooltip = "The sky's color worked out from the height of the first directional light: day, "
                                      "sunset, night. In place of zenith and horizon; the light itself reddens too" } )
                    .Field<&Sky::mHaze>( "haze",
                                         { .mMin = 0,
                                           .mMax = 20,
                                           .mTooltip = "Atmosphere: dust in the air. 0 none, 1 a clear day, 5 a "
                                                       "hazy one with a wide glow around the sun" } )
                    .Field<&Sky::mNight>( "night", { .mFlags = FieldInfo::Color,
                                                     .mTooltip = "Atmosphere: its color with the sun gone" } );
                reflection.Type<SkyZone>( "sky_zone" )
                    .Note( "A box the sky's light does not fill: a room, a cave. A smaller zone inside a larger one "
                           "has its own way there. Fog in it has as much light as it lets in" )
                    .Field<&SkyZone::mSize>( "size", { .mTooltip = "The room between its walls, in meters" } )
                    .Field<&SkyZone::mLight>( "light", { .mMin = 0,
                                                         .mMax = 1,
                                                         .mFlags = FieldInfo::Slider,
                                                         .mTooltip = "How much of the sky's light is let in: 0 none" } )
                    .Field<&SkyZone::mColor>( "color",
                                              { .mFlags = FieldInfo::Color,
                                                .mTooltip = "Its own light, from all around, so shade is not black" } )
                    .Field<&SkyZone::mFade>(
                        "fade", { .mMin = 0,
                                  .mMax = 100,
                                  .mTooltip = "How far outside the box, in meters, the sky is back in full" } );
                reflection.Type<Fog>( "fog" )
                    .Note( "Fog over the whole level: what is far takes its color. The level's first counts" )
                    .Field<&Fog::mColor>( "color",
                                          { .mFlags = FieldInfo::Color,
                                            .mTooltip = "What is far away turns into it; near the sky's horizon looks "
                                                        "natural" } )
                    .Field<&Fog::mDensity>( "density", { .mMin = 0,
                                                         .mMax = 1,
                                                         .mTooltip = "How much a meter of it hides: 0.01 leaves a "
                                                                     "third of what is 100 meters away, 0.1 of "
                                                                     "what is 10 away" } )
                    .Field<&Fog::mHeight>( "height", { .mTooltip = "Up to this height, in meters along Y, it is as "
                                                                   "thick as density says; thinner over it" } )
                    .Field<&Fog::mFalloff>( "falloff", { .mMin = 0,
                                                         .mMax = 10,
                                                         .mTooltip = "How quickly it thins over its height, a share "
                                                                     "a meter; 0 is as thick everywhere" } )
                    .Field<&Fog::mStart>( "start", { .mMin = 0, .mTooltip = "Meters from the camera that stay clear" } )
                    .Field<&Fog::mSky>( "sky", { .mMin = 0,
                                                 .mMax = 1,
                                                 .mFlags = FieldInfo::Slider,
                                                 .mTooltip = "How much of it covers the sky: 0 leaves it clear" } )
                    .Field<&Fog::mFromSky>(
                        "from_sky", { .mMin = 0,
                                      .mMax = 1,
                                      .mFlags = FieldInfo::Slider,
                                      .mTooltip = "How much of its color is the sky's behind it instead of its own: 1 "
                                                  "suits any hour of an atmosphere" } )
                    .Field<&Fog::mSunGlow>( "sun_glow",
                                            { .mMin = 0,
                                              .mMax = 10,
                                              .mTooltip = "How much brighter it is towards the sun: 1 as in life, 0 "
                                                          "the same every way. With the sun's shadows on, light "
                                                          "through a window or a crown is a shaft" } )
                    .Field<&Fog::mLampGlow>( "lamp_glow",
                                             { .mMin = 0,
                                               .mMax = 50,
                                               .mTooltip = "How much of the lamps' light shows in it: a spot light's "
                                                           "cone, a point light's halo. 1 as in life, thin fog needs "
                                                           "5-20 to be seen; 0 none" } );
                reflection.Type<PostProcess>( "post_process" )
                    .Note( "What the picture goes through before the screen: exposure, the glow of bright things, "
                           "colors. The level's first counts, and with none the picture is as it was drawn" )
                    .Field<&PostProcess::mExposure>(
                        "exposure",
                        { .mMin = -10, .mMax = 10, .mTooltip = "In stops: 1 is twice as bright, -1 half as bright" } )
                    .Field<&PostProcess::mBloom>( "bloom", { .mMin = 0,
                                                             .mMax = 4,
                                                             .mTooltip = "How strong the glow around bright things "
                                                                         "is; 0 none, which is cheaper" } )
                    .Field<&PostProcess::mBloomThreshold>(
                        "bloom_threshold", { .mMin = 0,
                                             .mMax = 100,
                                             .mTooltip = "How bright a thing glows from: 1 is a white wall in full "
                                                         "light, 0 makes everything glow" } )
                    .Field<&PostProcess::mContrast>(
                        "contrast", { .mMin = 0,
                                      .mMax = 2,
                                      .mFlags = FieldInfo::Slider,
                                      .mTooltip = "1 as it is; more, light is lighter and dark is darker" } )
                    .Field<&PostProcess::mSaturation>( "saturation", { .mMin = 0,
                                                                       .mMax = 2,
                                                                       .mFlags = FieldInfo::Slider,
                                                                       .mTooltip = "1 as it is, 0 black and white" } )
                    .Field<&PostProcess::mVignette>(
                        "vignette", { .mMin = 0,
                                      .mMax = 1,
                                      .mFlags = FieldInfo::Slider,
                                      .mTooltip = "How dark the picture's corners are; 0 not at all" } )
                    .Field<&PostProcess::mAmbientOcclusion>(
                        "ambient_occlusion",
                        { .mMin = 0,
                          .mMax = 4,
                          .mTooltip = "Soft shade in corners, in creases and under things, where less of the sky's "
                                      "light gets: 1 as it is, more is darker, 0 none, which is cheaper" } )
                    .Field<&PostProcess::mAmbientOcclusionRadius>(
                        "ambient_occlusion_radius",
                        { .mMin = 0.05f,
                          .mMax = 5,
                          .mTooltip = "How near things shade each other so, in meters: 1 for rooms and people, more "
                                      "for a wide landscape" } );
                reflection.Type<Particles>( "particles" )
                    .Note(
                        "Small pictures born at the entity and gone in a moment: smoke, sparks, fire, dust. They fly "
                        "along its +Y and touch nothing" )
                    .Field<&Particles::mPlaying>(
                        "playing", { .mTooltip = "New ones are born; turned off, those there live on, and turned on "
                                                 "again it begins anew" } )
                    .Field<&Particles::mRate>( "rate", { .mMin = 0, .mMax = 10000, .mTooltip = "How many a second" } )
                    .Field<&Particles::mBurst>(
                        "burst", { .mMin = 0, .mMax = 10000, .mTooltip = "How many at once as it begins: a blast" } )
                    .Field<&Particles::mDuration>(
                        "duration", { .mMin = 0,
                                      .mMax = 3600,
                                      .mTooltip = "For how many seconds they are born; 0 for ever. In the editor it "
                                                  "begins again when all are gone" } )
                    .Field<&Particles::mMost>(
                        "most", { .mMin = 0, .mMax = 20000, .mTooltip = "Never more than this at a time" } )
                    .Field<&Particles::mLifetime>(
                        "lifetime", { .mMin = 0, .mMax = 600, .mTooltip = "How many seconds one lives" } )
                    .Field<&Particles::mLifetimeSpread>(
                        "lifetime_spread", { .mMin = 0,
                                             .mMax = 1,
                                             .mFlags = FieldInfo::Slider,
                                             .mTooltip = "How much one's lifetime differs: a share of it, more or "
                                                         "less" } )
                    .Field<&Particles::mShape>(
                        "shape",
                        { .mTooltip = "Where they are born: at the entity, anywhere in a box or a sphere, or along "
                                      "the edge of a ring across its Y",
                          .mChoices = "point,box,sphere,ring" } )
                    .Field<&Particles::mShapeSize>(
                        "shape_size", { .mTooltip = "The box's, the sphere's or the ring's size across, in meters" } )
                    .Field<&Particles::mSpread>(
                        "spread", { .mMin = 0,
                                    .mMax = 180,
                                    .mFlags = FieldInfo::Angle,
                                    .mTooltip = "How far from the entity's +Y they fly: 0 a jet, 180 every way" } )
                    .Field<&Particles::mSpeed>( "speed", { .mTooltip = "How fast they are born, in meters a second" } )
                    .Field<&Particles::mSpeedSpread>(
                        "speed_spread", { .mMin = 0,
                                          .mMax = 1,
                                          .mFlags = FieldInfo::Slider,
                                          .mTooltip = "How much one's speed differs: a share of it, more or less" } )
                    .Field<&Particles::mAcceleration>(
                        "acceleration", { .mTooltip = "Meters a second, each second, in the world: 0, -9.8, 0 falls, "
                                                      "0, 1, 0 rises like smoke" } )
                    .Field<&Particles::mDrag>(
                        "drag", { .mMin = 0,
                                  .mMax = 100,
                                  .mTooltip = "How quickly the air stops them: 1 leaves a third of the speed after a "
                                              "second" } )
                    .Field<&Particles::mTurbulence>(
                        "turbulence", { .mMin = 0,
                                        .mMax = 100,
                                        .mTooltip = "Whirls of the air carry them, about this many meters a second: "
                                                    "0.3 for smoke, 1 for fire, more for a storm" } )
                    .Field<&Particles::mTurbulenceSize>(
                        "turbulence_size",
                        { .mMin = 0.01, .mMax = 1000, .mTooltip = "How big those whirls are, in meters" } )
                    .Field<&Particles::mWind>(
                        "wind", { .mTooltip = "The share of the level's `wind` that carries them: 1 for smoke and "
                                              "leaves, 0.3 for rain, 0 for none" } )
                    .Field<&Particles::mSwirl>( "swirl", { .mFlags = FieldInfo::Angle,
                                                           .mTooltip = "How far they go round the entity's Y in a "
                                                                       "second: a tornado, a portal; below 0 the "
                                                                       "other way" } )
                    .Field<&Particles::mPull>( "pull", { .mTooltip = "Meters a second toward the entity, where they "
                                                                     "stop; below 0 away from it: a blast's ring" } )
                    .Field<&Particles::mFollow>(
                        "follow", { .mTooltip = "They move with the entity; off, it leaves them behind as a trail" } )
                    .Field<&Particles::mTexture>( "texture", { .mTooltip = "The picture; none is a soft round spot",
                                                               .mAssetKind = cTextureKind.data() } )
                    .Field<&Particles::mColumns>(
                        "columns", { .mMin = 1,
                                     .mMax = 64,
                                     .mTooltip = "Pictures across, when the texture is a sheet of several" } )
                    .Field<&Particles::mRows>( "rows",
                                               { .mMin = 1, .mMax = 64, .mTooltip = "Pictures down the sheet" } )
                    .Field<&Particles::mPictures>(
                        "pictures", { .mTooltip = "What the sheet's pictures are for: played through a life, one "
                                                  "melting into the next, or a random one for each particle",
                                      .mChoices = "played,random" } )
                    .Field<&Particles::mSizeStart>( "size_start",
                                                    { .mMin = 0, .mMax = 100, .mTooltip = "Meters across when born" } )
                    .Field<&Particles::mSizeEnd>(
                        "size_end", { .mMin = 0, .mMax = 100, .mTooltip = "Meters across at the end of a life" } )
                    .Field<&Particles::mSizeSpread>(
                        "size_spread", { .mMin = 0,
                                         .mMax = 1,
                                         .mFlags = FieldInfo::Slider,
                                         .mTooltip = "How much one's size differs: a share of it, more or less" } )
                    .Field<&Particles::mColorStart>(
                        "color_start",
                        { .mFlags = FieldInfo::Color, .mTooltip = "When born; the picture is multiplied by it" } )
                    .Field<&Particles::mColorEnd>( "color_end",
                                                   { .mFlags = FieldInfo::Color,
                                                     .mTooltip = "At the end of a life: with no opacity, one fades "
                                                                 "out" } )
                    .Field<&Particles::mMiddle>(
                        "middle", { .mMin = 0,
                                    .mMax = 1,
                                    .mFlags = FieldInfo::Slider,
                                    .mTooltip = "The share of a life at which it has size_middle and color_middle, on "
                                                "the way from the start to the end; 0 goes straight" } )
                    .Field<&Particles::mSizeMiddle>(
                        "size_middle", { .mMin = 0, .mMax = 100, .mTooltip = "Meters across at the middle, if any" } )
                    .Field<&Particles::mColorMiddle>(
                        "color_middle", { .mFlags = FieldInfo::Color, .mTooltip = "At the middle, if any" } )
                    .Field<&Particles::mFadeIn>( "fade_in", { .mMin = 0,
                                                              .mMax = 1,
                                                              .mFlags = FieldInfo::Slider,
                                                              .mTooltip = "The share of a life one appears in; 0 at "
                                                                          "once" } )
                    .Field<&Particles::mIntensity>(
                        "intensity",
                        { .mMin = 0, .mMax = 100, .mTooltip = "How bright: over 1 it glows, with post_process.bloom" } )
                    .Field<&Particles::mSpin>( "spin", { .mMin = 0,
                                                         .mMax = 3600,
                                                         .mFlags = FieldInfo::Angle,
                                                         .mTooltip = "How fast one turns at most, a second, either "
                                                                     "way; 0 keeps them upright" } )
                    .Field<&Particles::mFacing>(
                        "facing", { .mTooltip = "Which way it is turned: to the eye; flat across the entity's Y, as a "
                                                "ring on water; or tumble - every way in turn, by its spin -, as a "
                                                "leaf",
                                    .mChoices = "eye,flat,tumble" } )
                    .Field<&Particles::mStretch>(
                        "stretch", { .mMin = 0,
                                     .mMax = 10,
                                     .mTooltip = "Drawn out along its flight by this many seconds of it: 0.05 makes "
                                                 "streaks of sparks" } )
                    .Field<&Particles::mSoftness>(
                        "softness", { .mMin = 0,
                                      .mMax = 100,
                                      .mTooltip = "It fades this many meters before what it goes into - the ground, a "
                                                  "wall -; 0 is cut off by it with a sharp edge, and cheaper" } )
                    .Field<&Particles::mGlow>(
                        "glow", { .mTooltip = "Adds its light to what is behind instead of hiding it: fire, sparks" } )
                    .Field<&Particles::mLit>(
                        "lit", { .mTooltip = "The world's lights and shadows fall on it: smoke, dust. Off, it is as "
                                             "bright anywhere, and cheaper" } );
                reflection.Type<Model>( "model" )
                    .Note( "A model drawn where the entity is" )
                    .Field<&Model::mAsset>( "asset", { .mTooltip = "The model's file: .glb, .gltf, .fbx, .obj",
                                                       .mAssetKind = cModelKind.data() } )
                    .Field<&Model::mMaterials>( "materials",
                                                { .mTooltip = "One for each of its meshes, in order; an empty one is "
                                                              "the model's own, or the standard material",
                                                  .mAssetKind = cMaterialKind.data() } )
                    .Field<&Model::mTint>(
                        "tint", { .mFlags = FieldInfo::Color, .mTooltip = "Its colors are multiplied by it" } )
                    .Field<&Model::mCastsShadows>( "casts_shadows",
                                                   { .mTooltip = "Off, light goes through it: a lamp's shade" } )
                    .Field<&Model::mTakesDecals>(
                        "takes_decals", { .mTooltip = "Off, decals do not lie on it: a cart that rolls over a marking. "
                                                      "A model with a skeleton takes only those hung on its "
                                                      "bones" } );
                reflection.Type<Decal>( "decal" )
                    .Note( "A material laid over the models in a box, looking down the entity's -Z: a stain, a "
                           "road's marking, a bullet's hole. Turned by -90° about X, it lies on the ground. With a "
                           "bone_attachment, a child of a model with a skeleton, it lies on that model alone and "
                           "bends with its skin: a wound, mud, a tattoo" )
                    .Field<&Decal::mMaterial>(
                        "material", { .mTooltip = "What is laid: its base_color_map's transparent parts leave the "
                                                  "surface as it is, a normal_map and emission count too",
                                      .mAssetKind = cMaterialKind.data() } )
                    .Field<&Decal::mSize>( "size", { .mTooltip = "Its box in meters: across, up, and how deep it "
                                                                 "reaches, half before the entity and half behind" } )
                    .Field<&Decal::mTint>( "tint",
                                           { .mFlags = FieldInfo::Color,
                                             .mTooltip = "Its colors are multiplied by it; its opacity fades it" } )
                    .Field<&Decal::mAngle>( "angle",
                                            { .mMin = 0,
                                              .mMax = 180,
                                              .mFlags = FieldInfo::Angle,
                                              .mTooltip = "A surface turned from it by more has none of it: keeps it "
                                                          "off the sides of what it lies on" } )
                    .Field<&Decal::mOrder>( "order",
                                            { .mTooltip = "Of two in one place, the greater lies over the other" } )
                    .Field<&Decal::mCustom>(
                        "custom", { .mTooltip = "Three numbers its material's own WGSL reads as in.custom: how far a "
                                                "stain has spread, how dry it is. The standard material has no use "
                                                "for them" } );
                reflection.Type<Grass>( "grass" )
                    .Note( "Grass over the entity's own model, whatever its shape: a field, hills. Drawn by the GPU "
                           "alone, with no model of its own; the level's wind moves it" )
                    .Field<&Grass::mDensity>( "density", { .mMin = 0,
                                                           .mMax = 1000,
                                                           .mTooltip = "Blades on a square meter near the camera; "
                                                                       "farther there are fewer, and wider" } )
                    .Field<&Grass::mHeight>( "height", { .mMin = 0, .mMax = 5, .mTooltip = "A blade's, in meters" } )
                    .Field<&Grass::mWidth>( "width", { .mMin = 0.001f, .mMax = 1, .mTooltip = "A blade's, in meters" } )
                    .Field<&Grass::mColor>( "color", { .mFlags = FieldInfo::Color, .mTooltip = "At the tips" } )
                    .Field<&Grass::mRootColor>(
                        "root_color", { .mFlags = FieldInfo::Color,
                                        .mTooltip = "At the ground: near the ground's own color looks natural" } )
                    .Field<&Grass::mVariation>( "variation",
                                                { .mMin = 0,
                                                  .mMax = 1,
                                                  .mFlags = FieldInfo::Slider,
                                                  .mTooltip = "How unlike each other the blades are: 0 a lawn, 1 a "
                                                              "meadow with patches" } )
                    .Field<&Grass::mDistance>(
                        "distance", { .mMin = 1, .mMax = 1000, .mTooltip = "Meters from the camera it is seen to" } )
                    .Field<&Grass::mMaxSlope>( "max_slope", { .mMin = 0,
                                                              .mMax = 90,
                                                              .mFlags = FieldInfo::Angle,
                                                              .mTooltip = "It does not grow on steeper ground" } )
                    .Field<&Grass::mLayer>( "layer", { .mMin = 0,
                                                       .mMax = 4,
                                                       .mTooltip = "On a terrain, only where this layer of it is "
                                                                   "painted, from 1; 0 all over" } );
                reflection.Type<Wind>( "wind" )
                    .Note( "The level's wind: it blows along the ground down the entity's -Z, in waves of gusts, and "
                           "moves the grass. The level's first counts" )
                    .Field<&Wind::mStrength>( "strength", { .mMin = 0,
                                                            .mMax = 5,
                                                            .mTooltip = "How far it lays the grass: 0.2 a breeze, 1 a "
                                                                        "strong wind" } )
                    .Field<&Wind::mSpeed>( "speed",
                                           { .mMin = 0, .mMax = 100, .mTooltip = "Meters a second the gusts run at" } )
                    .Field<&Wind::mGusts>( "gusts", { .mMin = 0,
                                                      .mMax = 1,
                                                      .mFlags = FieldInfo::Slider,
                                                      .mTooltip = "The share of it that comes in waves; the rest "
                                                                  "blows all the time" } )
                    .Field<&Wind::mGustSize>(
                        "gust_size", { .mMin = 0.5f, .mMax = 500, .mTooltip = "Meters from one wave to the next" } );
                reflection.Type<Water>( "water" )
                    .Note( "A lake or a pool: a flat surface across its entity's X and Z. It shows what is under it, "
                           "mirrors what stands over it and ripples in the level's `wind`. A `rigid_body` floats in it "
                           "by its `buoyancy`, a script asks where it is: `water.surface( at )`" )
                    .Field<&Water::mWidth>( "width", { .mMin = 0, .mTooltip = "Meters along its X" } )
                    .Field<&Water::mLength>( "length", { .mMin = 0, .mTooltip = "Meters along its Z" } )
                    .Field<&Water::mColor>( "color",
                                            { .mTooltip = "What its depths look like where the bottom is not seen" } )
                    .Field<&Water::mClarity>( "clarity",
                                              { .mMin = 0.01f,
                                                .mMax = 200,
                                                .mTooltip = "Meters of it through which next to nothing is seen: a "
                                                            "forest lake 3, a pool 20" } )
                    .Field<&Water::mWaves>( "waves", { .mMin = 0,
                                                       .mMax = 3,
                                                       .mTooltip = "How rough its ripples are: 0 a mirror, 1 a breeze; "
                                                                   "a gust of the level's `wind` makes them rougher "
                                                                   "where it passes" } )
                    .Field<&Water::mWaveSize>(
                        "wave_size",
                        { .mMin = 0.1f, .mMax = 50, .mTooltip = "Meters from one ripple to the next, the largest" } )
                    .Field<&Water::mFoam>( "foam", { .mMin = 0,
                                                     .mMax = 5,
                                                     .mTooltip = "How deep the water is, in meters, where the foam "
                                                                 "along its shore ends; 0, no foam" } );
                // Scripts draw too: debug_draw.line( from, to, color ).
                reflection.Type<DebugDraw>( "debug_draw" )
                    .Service()
                    .Method<&DebugDraw::Line>( "line", { .mTooltip = nullptr, .mParameters = "from, to, color" } )
                    .Method<static_cast<void ( DebugDraw::* )( vec3, vec3, Color )>( &DebugDraw::Box )>(
                        "box", { .mTooltip = "A box along the world's axes.", .mParameters = "min, max, color" } )
                    .Method<&DebugDraw::Sphere>( "sphere", { .mTooltip = "Three circles, one about each axis.",
                                                             .mParameters = "centre, radius, color" } );
                DescribeTerrain( reflection, componentTypes );
                DescribeScatter( reflection, componentTypes );
                componentTypes.Add<Camera>( "rendering" );
                componentTypes.Add<DirectionalLight>( "lighting" );
                componentTypes.Add<PointLight>( "lighting" );
                componentTypes.Add<SpotLight>( "lighting" );
                componentTypes.Add<Sky>( "lighting" );
                componentTypes.Add<SkyZone>( "lighting" );
                componentTypes.Add<Fog>( "lighting" );
                componentTypes.Add<PostProcess>( "rendering" );
                componentTypes.Add<Particles>( "rendering" );
                componentTypes.Add<Model>( "rendering" );
                componentTypes.Add<Decal>( "rendering" );
                componentTypes.Add<Grass>( "rendering" );
                componentTypes.Add<Wind>( "rendering" );
                componentTypes.Add<Water>( "rendering" );
            },
        .mCreate = [&assets]( World& world ) -> Scope<Module> { return CreateScope<Render>( world, assets ); },
        .mScripts = &ScriptsOfRender,
        .mInEditor = true,
    };
}
}
