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
                                                                 "times: for the 4 lamps nearest the camera" } );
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
                        "shadows", { .mTooltip = "Not through walls. Drawn for the 8 lamps nearest the camera" } );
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
                                                          .mTooltip = "The sun's radius; 0 shows none" } );
                reflection.Type<SkyZone>( "sky_zone" )
                    .Note( "A box the sky's light does not fill: a room, a cave. A smaller zone inside a larger one "
                           "has its own way there" )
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
                reflection.Type<Model>( "model" )
                    .Note( "A model drawn where the entity is" )
                    .Field<&Model::mAsset>( "asset", { .mTooltip = "The model's file: .glb, .gltf, .fbx, .obj",
                                                       .mAssetKind = cModelKind.data() } )
                    .Field<&Model::mMaterials>(
                        "materials",
                        { .mTooltip = "One for each of its meshes, in order; an empty one is the standard material",
                          .mAssetKind = cMaterialKind.data() } )
                    .Field<&Model::mTint>(
                        "tint", { .mFlags = FieldInfo::Color, .mTooltip = "Its colors are multiplied by it" } )
                    .Field<&Model::mCastsShadows>( "casts_shadows",
                                                   { .mTooltip = "Off, light goes through it: a lamp's shade" } );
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
