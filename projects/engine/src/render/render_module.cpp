#include "bubble/core/profile.hpp"
#include "bubble/render/render_scene.hpp"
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
    vector<AssetRef<MaterialAsset>> mMaterials;
};

class Render final : public Module
{
public:
    Render( World& world, AssetRegistry& assets ) : mWorld( world ), mAssets( assets )
    {
        world.OnAdded<Model>( [this]( Entity entity ) { Build( entity ); } );
        world.OnChanged<Model>( "asset"_n, [this]( Entity entity ) { Build( entity ); } );
        world.OnChanged<Model>( "materials"_n, [this]( Entity entity ) { Build( entity ); } );
        world.OnRemoved<Model>( [this]( Entity entity ) { mWorld.GetScene().Remove<ModelRuntime>( entity ); } );
        world.AddStep( Phase::Render, [this]( f32 ) { Gather(); } );
        world.GetServices().Add( mScene );
        world.GetServices().Add( mDebug );
    }

private:
    void Build( Entity entity )
    {
        Scene& scene = mWorld.GetScene();
        const Model& model = scene.Get<Model>( entity );
        // None chosen yet - a model just added in the editor - draws nothing,
        // and an empty slot draws the standard material.
        ModelRuntime runtime{ .mModel =
                                  model.mAsset ? mAssets.Load<ModelAsset>( model.mAsset ) : AssetRef<ModelAsset>(),
                              .mMaterials = {} };
        for ( const AssetId& materialId : model.mMaterials )
            runtime.mMaterials.push_back( materialId ? mAssets.Load<MaterialAsset>( materialId )
                                                     : AssetRef<MaterialAsset>() );
        scene.Add<ModelRuntime>( entity, std::move( runtime ) );
    }

    mat4 WorldOf( Entity entity ) const
    {
        const auto worldMaybe = mWorld.GetScene().TryGet<WorldTransform>( entity );
        return worldMaybe ? worldMaybe->mMatrix : mat4( 1.0f );
    }

    static vec3 Radiance( const Color& color, f32 intensity ) { return vec3( ToLinear( color ) ) * intensity; }

    static vec3 Forward( const mat4& world )
    {
        return glm::normalize( vec3( world * vec4( 0.0f, 0.0f, -1.0f, 0.0f ) ) );
    }

    void Gather()
    {
        BUBBLE_PROFILE_ZONE_NAMED( "Render: gather" );
        Scene& scene = mWorld.GetScene();
        mScene.mItems.clear();
        mScene.mSkins.clear();
        mScene.mLights.clear();
        mScene.mCameras.clear();
        mScene.mSkyMaybe.reset();
        mScene.mSkyZones.clear();
        mScene.mLines = mDebug.Take();
        mScene.mTime = static_cast<f32>( static_cast<f64>( mWorld.Steps() ) + mWorld.Alpha() ) * mWorld.FixedDt();
        scene.ForEach<ModelRuntime, Model>( [&]( Entity entity, const ModelRuntime& runtime, const Model& model ) {
            RenderItem& item = mScene.mItems.emplace_back( RenderItem{ .mEntity = entity,
                                                                       .mModel = runtime.mModel,
                                                                       .mMaterials = runtime.mMaterials,
                                                                       .mWorld = WorldOf( entity ),
                                                                       .mTint = ToLinear( model.mTint ),
                                                                       .mSkinFirst = 0,
                                                                       .mSkinCount = 0,
                                                                       .mCastsShadows = model.mCastsShadows } );
            if ( const auto skinMaybe = scene.TryGet<SkinPose>( entity ) )
            {
                item.mSkinFirst = static_cast<u32>( mScene.mSkins.size() );
                item.mSkinCount = static_cast<u32>( skinMaybe->mMatrices.size() );
                mScene.mSkins.insert( mScene.mSkins.end(), skinMaybe->mMatrices.begin(), skinMaybe->mMatrices.end() );
            }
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
            const mat4 world = WorldOf( entity );
            mScene.mLights.push_back( RenderLight{ .mKind = RenderLightKind::Point,
                                                   .mPosition = vec3( world[3] ),
                                                   .mDirection = Forward( world ),
                                                   .mRadiance = Radiance( light.mColor, light.mIntensity ),
                                                   .mRange = light.mRange,
                                                   .mInnerCos = -1,
                                                   .mOuterCos = -1,
                                                   .mShadows = light.mShadows,
                                                   .mEntity = entity } );
        } );
        scene.ForEach<SpotLight>( [&]( Entity entity, const SpotLight& light ) {
            const mat4 world = WorldOf( entity );
            mScene.mLights.push_back( RenderLight{ .mKind = RenderLightKind::Spot,
                                                   .mPosition = vec3( world[3] ),
                                                   .mDirection = Forward( world ),
                                                   .mRadiance = Radiance( light.mColor, light.mIntensity ),
                                                   .mRange = light.mRange,
                                                   .mInnerCos = cos( light.mInnerAngle ),
                                                   .mOuterCos = cos( light.mOuterAngle ),
                                                   .mShadows = light.mShadows,
                                                   .mEntity = entity } );
        } );
        scene.ForEach<Sky>( [&]( Entity, const Sky& sky ) {
            if ( not mScene.mSkyMaybe )
                mScene.mSkyMaybe = ToRenderSky( sky );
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

    World& mWorld;
    AssetRegistry& mAssets;
    RenderScene mScene;
    DebugDraw mDebug;
};
}

RenderSky ToRenderSky( const Sky& sky )
{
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
                const FieldInfo color{ .mFlags = FieldInfo::Color };
                const FieldInfo angle{ .mMin = 0, .mMax = 90, .mFlags = FieldInfo::Angle };
                reflection.Type<Camera>( "camera" )
                    .Field<&Camera::mFov>( "fov", { .mMin = 1, .mMax = 179, .mFlags = FieldInfo::Angle } )
                    .Field<&Camera::mNear>( "near" )
                    .Field<&Camera::mFar>( "far" );
                reflection.Type<DirectionalLight>( "directional_light" )
                    .Field<&DirectionalLight::mColor>( "color", color )
                    .Field<&DirectionalLight::mIntensity>( "intensity" )
                    .Field<&DirectionalLight::mShadows>( "shadows" )
                    .Field<&DirectionalLight::mShadowDistance>(
                        "shadow_distance", { .mMin = 1,
                                             .mMax = 2000,
                                             .mTooltip = "How far from the camera its shadows are drawn, in meters: "
                                                         "the shorter, the finer they are." } );
                reflection.Type<PointLight>( "point_light" )
                    .Field<&PointLight::mColor>( "color", color )
                    .Field<&PointLight::mIntensity>( "intensity" )
                    .Field<&PointLight::mRange>( "range" )
                    .Field<&PointLight::mShadows>(
                        "shadows",
                        { .mTooltip = "The dearest of shadows: drawn six times. For the lamps nearest the camera." } );
                reflection.Type<SpotLight>( "spot_light" )
                    .Field<&SpotLight::mColor>( "color", color )
                    .Field<&SpotLight::mIntensity>( "intensity" )
                    .Field<&SpotLight::mRange>( "range" )
                    .Field<&SpotLight::mInnerAngle>( "inner_angle", angle )
                    .Field<&SpotLight::mOuterAngle>( "outer_angle", angle )
                    .Field<&SpotLight::mShadows>( "shadows",
                                                  { .mTooltip = "Drawn for the lamps nearest the camera." } );
                reflection.Type<Sky>( "sky" )
                    .Field<&Sky::mZenith>( "zenith", color )
                    .Field<&Sky::mHorizon>( "horizon", color )
                    .Field<&Sky::mGround>( "ground", color )
                    .Field<&Sky::mIntensity>( "intensity", { .mMin = 0, .mMax = 10, .mTooltip = "How bright it is." } )
                    .Field<&Sky::mLight>( "light", { .mMin = 0,
                                                     .mMax = 4,
                                                     .mTooltip = "How much of it lights surfaces and shows in them: "
                                                                 "less for a level indoors." } )
                    .Field<&Sky::mSunSize>( "sun_size", { .mMin = 0,
                                                          .mMax = 45,
                                                          .mFlags = FieldInfo::Angle,
                                                          .mTooltip = "The sun's radius; 0 shows none." } );
                reflection.Type<SkyZone>( "sky_zone" )
                    .Field<&SkyZone::mSize>( "size", { .mTooltip = "The room between its walls, in meters." } )
                    .Field<&SkyZone::mLight>( "light", { .mMin = 0,
                                                         .mMax = 1,
                                                         .mFlags = FieldInfo::Slider,
                                                         .mTooltip = "How much of the sky's light is let in." } )
                    .Field<&SkyZone::mColor>(
                        "color", { .mFlags = FieldInfo::Color, .mTooltip = "Its own light, from all around." } )
                    .Field<&SkyZone::mFade>( "fade",
                                             { .mMin = 0,
                                               .mMax = 100,
                                               .mTooltip = "How far outside, in meters, the sky is back in full." } );
                reflection.Type<Model>( "model" )
                    .Field<&Model::mAsset>( "asset", { .mAssetKind = cModelKind.data() } )
                    .Field<&Model::mMaterials>( "materials", { .mAssetKind = cMaterialKind.data() } )
                    .Field<&Model::mTint>( "tint", color )
                    .Field<&Model::mCastsShadows>( "casts_shadows" );
                // Scripts draw too: debug_draw.line( from, to, color ).
                reflection.Type<DebugDraw>( "debug_draw" )
                    .Service()
                    .Method<&DebugDraw::Line>( "line", { .mTooltip = nullptr, .mParameters = "from, to, color" } )
                    .Method<static_cast<void ( DebugDraw::* )( vec3, vec3, Color )>( &DebugDraw::Box )>(
                        "box", { .mTooltip = "A box along the world's axes.", .mParameters = "min, max, color" } )
                    .Method<&DebugDraw::Sphere>( "sphere", { .mTooltip = "Three circles, one about each axis.",
                                                             .mParameters = "centre, radius, color" } );
                componentTypes.Add<Camera>( "rendering" );
                componentTypes.Add<DirectionalLight>( "lighting" );
                componentTypes.Add<PointLight>( "lighting" );
                componentTypes.Add<SpotLight>( "lighting" );
                componentTypes.Add<Sky>( "lighting" );
                componentTypes.Add<SkyZone>( "lighting" );
                componentTypes.Add<Model>( "rendering" );
            },
        .mCreate = [&assets]( World& world ) -> Scope<Module> { return CreateScope<Render>( world, assets ); },
        .mInEditor = true,
    };
}
}
