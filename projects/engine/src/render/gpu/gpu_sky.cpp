#include "gpu_sky.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/gpu_binding.hpp"
#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/gpu/shaders.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "gpu_materials.hpp"

namespace bubble
{
struct GpuSky::Uniforms
{
    mat4 mScreenToDirection{ 1.0f };
    vec3 mZenith{ 0.0f };
    f32 mSunSize = 0;
    alignas( 16 ) vec3 mHorizon{ 0.0f };
    alignas( 16 ) vec3 mGround{ 0.0f };
    alignas( 16 ) vec3 mToSun{ 0.0f };
    alignas( 16 ) vec3 mSunRadiance{ 0.0f };
    f32 mEyeHeight = 0;
    vec3 mSunAbove{ 0.0f };
    f32 mOfAir = 0;
    FogData mFog;
};

namespace
{
// Kept in step with sky.wgsl.
constexpr i32 cSpecularSize = 128;
constexpr u32 cSpecularLevels = 6;
constexpr i32 cDiffuseSize = 16;
constexpr u32 cFaces = 6;
// atmosphere.wgsl's; the view's is in it.
constexpr ivec2 cThroughSize{ 256, 64 };
constexpr ivec2 cAgainSize{ 32, 32 };
constexpr ivec2 cViewSize{ 128, 96 };

GpuTexture MakeAir( const Gpu& gpu, ivec2 size, string_view label )
{
    return GpuTexture( gpu,
                       GpuTextureOptions{ .mSize = size,
                                          .mMips = 1,
                                          .mFormat = cHdrFormat,
                                          .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                          .mLabel = label } );
}

// Whether the cube maps of `drawn` would do for `sky`: the same, or a sun
// moved by less than anyone sees - it moves every frame of a day that passes.
bool LooksAlike( const array<vec3, 6>& drawn, const array<vec3, 6>& sky )
{
    constexpr f32 cTurn = 0.002f;
    constexpr f32 cShare = 0.005f;
    for ( size_t at = 0; at < 3; ++at )
        if ( drawn[at] != sky[at] )
            return false;
    if ( glm::distance( drawn[3], sky[3] ) > cTurn )
        return false;
    for ( size_t at = 4; at < 6; ++at )
        if ( glm::distance( drawn[at], sky[at] ) > cShare * glm::length( sky[at] ) )
            return false;
    return true;
}

GpuTexture MakeCube( const Gpu& gpu, i32 size, u32 levels, string_view label )
{
    return GpuTexture( gpu,
                       GpuTextureOptions{ .mSize = ivec2( size ),
                                          .mMips = levels,
                                          .mFormat = cHdrFormat,
                                          .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                          .mCube = true,
                                          .mLabel = label } );
}

WGPUBindGroupLayoutEntry CubeEntry( u32 binding )
{
    WGPUBindGroupLayoutEntry entry = TextureEntry( binding, WGPUTextureSampleType_Float );
    entry.texture.viewDimension = WGPUTextureViewDimension_Cube;
    return entry;
}
}

GpuSky::GpuSky( Gpu& gpu, u32 samples ) : mGpu( gpu )
{
    static_assert( sizeof( Uniforms ) == 224 );
    static_assert( offsetof( Uniforms, mHorizon ) == 80 );
    static_assert( offsetof( Uniforms, mSunRadiance ) == 128 );
    static_assert( offsetof( Uniforms, mSunAbove ) == 144 );
    static_assert( offsetof( Uniforms, mFog ) == 160 );
    mShader =
        CreateShader( gpu, format( "{}\n{}", EngineShader( "sky.wgsl" ), EngineShader( "fog.wgsl" ) ), "sky.wgsl" );
    mLayout = CreateLayout(
        gpu, "sky",
        vector<WGPUBindGroupLayoutEntry>{ BufferEntry( 0, WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform ),
                                          SamplerEntry( 1, WGPUSamplerBindingType_Filtering ),
                                          TextureEntry( 2, WGPUTextureSampleType_Float ), VolumeEntry( 3 ) } );
    mLightLayout =
        CreateLayout( gpu, "sky light",
                      vector<WGPUBindGroupLayoutEntry>{ CubeEntry( 0 ), CubeEntry( 1 ),
                                                        SamplerEntry( 2, WGPUSamplerBindingType_Filtering ),
                                                        TextureEntry( 3, WGPUTextureSampleType_UnfilterableFloat ) } );
    const auto pipeline = [&]( string_view fragment, opt<GpuDepthOptions> depth, u32 ofPixel ) {
        return CreateRenderPipeline( gpu, GpuPipelineOptions{ .mLabel = string( fragment ),
                                                              .mShader = mShader.Get(),
                                                              .mVertexEntry = "vs_main",
                                                              .mFragmentEntry = string( fragment ),
                                                              .mBindGroupLayouts = { mLayout.Get() },
                                                              .mVertexBuffers = {},
                                                              .mColorFormat = cHdrFormat,
                                                              .mDepth = depth,
                                                              .mTopology = WGPUPrimitiveTopology_TriangleList,
                                                              .mCullMode = WGPUCullMode_None,
                                                              .mBlend = false,
                                                              .mSamples = ofPixel } );
    };
    // Drawn first, it leaves the depth clear for the surfaces.
    mBackground = pipeline( "fs_background",
                            GpuDepthOptions{ .mFormat = cDepthFormat,
                                             .mCompare = WGPUCompareFunction_Always,
                                             .mWrite = false,
                                             .mBias = 0,
                                             .mBiasSlopeScale = 0 },
                            samples );
    mSpecular = pipeline( "fs_specular", nullopt, 1 );
    mDiffuse = pipeline( "fs_diffuse", nullopt, 1 );

    WGPUSamplerDescriptor sampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sampler.label = ToGpuString( "sky" );
    sampler.magFilter = WGPUFilterMode_Linear;
    sampler.minFilter = WGPUFilterMode_Linear;
    sampler.mipmapFilter = WGPUMipmapFilterMode_Linear;
    mSampler = GpuSamplerHandle( wgpuDeviceCreateSampler( gpu.Device(), &sampler ) );
    mUniforms = GpuBuffer( gpu, WGPUBufferUsage_Uniform, sizeof( Uniforms ), "sky" );

    mAirShader = CreateShader( gpu, EngineShader( "atmosphere.wgsl" ), "atmosphere.wgsl" );
    mAirLayout = CreateLayout(
        gpu, "air",
        vector<WGPUBindGroupLayoutEntry>{ BufferEntry( 0, WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform ),
                                          SamplerEntry( 1, WGPUSamplerBindingType_Filtering ),
                                          TextureEntry( 2, WGPUTextureSampleType_Float ),
                                          TextureEntry( 3, WGPUTextureSampleType_Float ) } );
    const auto airPipeline = [&]( string_view fragment ) {
        return CreateRenderPipeline( gpu, GpuPipelineOptions{ .mLabel = string( fragment ),
                                                              .mShader = mAirShader.Get(),
                                                              .mVertexEntry = "vs_main",
                                                              .mFragmentEntry = string( fragment ),
                                                              .mBindGroupLayouts = { mAirLayout.Get() },
                                                              .mVertexBuffers = {},
                                                              .mColorFormat = cHdrFormat,
                                                              .mDepth = nullopt,
                                                              .mTopology = WGPUPrimitiveTopology_TriangleList,
                                                              .mCullMode = WGPUCullMode_None,
                                                              .mBlend = false } );
    };
    mAirThrough = airPipeline( "fs_through" );
    mAirAgain = airPipeline( "fs_again" );
    mAirView = airPipeline( "fs_view" );
    WGPUSamplerDescriptor airSampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
    airSampler.label = ToGpuString( "air" );
    airSampler.magFilter = WGPUFilterMode_Linear;
    airSampler.minFilter = WGPUFilterMode_Linear;
    mAirSampler = GpuSamplerHandle( wgpuDeviceCreateSampler( gpu.Device(), &airSampler ) );
    mAirUniforms = GpuBuffer( gpu, WGPUBufferUsage_Uniform, sizeof( vec4 ), "air" );
    mNoAir = MakeAir( gpu, ivec2( 1 ), "no air" );
}

void GpuSky::Prepare( WGPUCommandEncoder encoder,
                      RenderView::SkyLight& light,
                      const RenderSky& sky,
                      const mat4& screenToDirection,
                      const FogData& fog,
                      f32 eyeHeight,
                      WGPUTextureView occlusionMap,
                      WGPUTextureView fogVolume,
                      OptRef<const RenderLight> sunMaybe )
{
    Uniforms uniforms{ .mScreenToDirection = screenToDirection,
                       .mZenith = sky.mZenith,
                       .mSunSize = 0,
                       .mHorizon = sky.mHorizon,
                       .mGround = sky.mGround,
                       .mToSun = vec3( 0.0f ),
                       .mSunRadiance = vec3( 0.0f ),
                       .mEyeHeight = eyeHeight,
                       .mFog = fog };
    if ( sunMaybe )
    {
        uniforms.mSunSize = sky.mSunSize;
        uniforms.mToSun = -sunMaybe->mDirection;
        uniforms.mSunRadiance = sunMaybe->mRadiance;
    }
    if ( sky.mAtmosphere )
    {
        uniforms.mSunAbove = sky.mSunAbove;
        uniforms.mOfAir = 1;
        BakeAir( encoder, light, clamp( uniforms.mToSun.y, -1.0f, 1.0f ), sky.mHaze );
    }
    else if ( light.mAirView )
    {
        light.mAirThrough = {};
        light.mAirAgain = {};
        light.mAirView = {};
        light.mAirHaze.reset();
        light.mAirSunUp.reset();
        light.mSkyGroup = {};
    }
    if ( not light.mSkyGroup or light.mFogVolume != fogVolume )
    {
        light.mFogVolume = fogVolume;
        light.mSkyGroup = CreateGroup(
            mGpu, "sky", mLayout.Get(),
            vector<WGPUBindGroupEntry>{ BufferBinding( 0, mUniforms ), SamplerBinding( 1, mAirSampler.Get() ),
                                        TextureBinding( 2, light.mAirView ? light.mAirView.View() : mNoAir.View() ),
                                        TextureBinding( 3, fogVolume ) } );
    }
    mUniforms.Write( mGpu, 0, AsBytes( uniforms ) );

    if ( not light.mSpecular )
    {
        light.mSpecular = MakeCube( mGpu, cSpecularSize, cSpecularLevels, "sky reflections" );
        light.mDiffuse = MakeCube( mGpu, cDiffuseSize, 1, "sky diffuse" );
    }
    if ( not light.mGroup )
        light.mGroup = CreateGroup( mGpu, "sky light", mLightLayout.Get(),
                                    vector<WGPUBindGroupEntry>{ TextureBinding( 0, light.mSpecular.View() ),
                                                                TextureBinding( 1, light.mDiffuse.View() ),
                                                                SamplerBinding( 2, mSampler.Get() ),
                                                                TextureBinding( 3, occlusionMap ) } );
    // The sun lights the air alone: a sky of colors is the same under any.
    const bool ofAir = sky.mAtmosphere;
    const array<vec3, 6> drawn{ sky.mZenith,
                                // The haze shows in no other color.
                                ofAir ? vec3( sky.mHaze ) : sky.mHorizon, sky.mGround,
                                ofAir ? uniforms.mToSun : vec3( 0.0f ), ofAir ? uniforms.mSunAbove : vec3( 0.0f ),
                                ofAir ? uniforms.mSunRadiance : vec3( 0.0f ) };
    if ( not light.mDrawnOf or not LooksAlike( *light.mDrawnOf, drawn ) )
    {
        Bake( encoder, light );
        light.mDrawnOf = drawn;
    }
}

void GpuSky::BakeAir( WGPUCommandEncoder encoder, RenderView::SkyLight& light, f32 sunUp, f32 haze )
{
    const bool hazeChanged = light.mAirHaze != haze;
    if ( not hazeChanged and light.mAirSunUp == sunUp )
        return;
    BUBBLE_PROFILE_ZONE_NAMED( "Sky: air" );
    if ( not light.mAirView )
    {
        light.mAirThrough = MakeAir( mGpu, cThroughSize, "light through air" );
        light.mAirAgain = MakeAir( mGpu, cAgainSize, "light on in air" );
        light.mAirView = MakeAir( mGpu, cViewSize, "air as seen" );
        light.mSkyGroup = {};
    }
    mAirUniforms.Write( mGpu, 0, AsBytes( vec4( sunUp, haze, 0.0f, 0.0f ) ) );
    const auto draw = [&]( const GpuTexture& into, const GpuRenderPipelineHandle& pipeline, WGPUTextureView through,
                           WGPUTextureView again ) {
        const GpuBindGroupHandle group = CreateGroup(
            mGpu, "air", mAirLayout.Get(),
            vector<WGPUBindGroupEntry>{ BufferBinding( 0, mAirUniforms ), SamplerBinding( 1, mAirSampler.Get() ),
                                        TextureBinding( 2, through ), TextureBinding( 3, again ) } );
        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        color.view = into.View();
        color.loadOp = WGPULoadOp_Clear;
        color.storeOp = WGPUStoreOp_Store;
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.label = ToGpuString( "air" );
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &color;
        descriptor.timestampWrites = mGpu.TimePass( "air" );
        const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder, &descriptor ) );
        wgpuRenderPassEncoderSetPipeline( pass.Get(), pipeline.Get() );
        wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, group.Get(), 0, nullptr );
        wgpuRenderPassEncoderDraw( pass.Get(), 3, 1, 0, 0 );
        wgpuRenderPassEncoderEnd( pass.Get() );
    };
    // The first two are for every height of the sun.
    if ( hazeChanged )
    {
        draw( light.mAirThrough, mAirThrough, mNoAir.View(), mNoAir.View() );
        draw( light.mAirAgain, mAirAgain, light.mAirThrough.View(), mNoAir.View() );
    }
    draw( light.mAirView, mAirView, light.mAirThrough.View(), light.mAirAgain.View() );
    light.mAirHaze = haze;
    light.mAirSunUp = sunUp;
}

void GpuSky::Bake( WGPUCommandEncoder encoder, RenderView::SkyLight& light )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Sky: bake" );
    const auto draw = [&]( const GpuTexture& cube, WGPURenderPipeline pipeline ) {
        for ( u32 passIndex = 0; passIndex < cube.Mips() * cFaces; ++passIndex )
        {
            const GpuTextureViewHandle view = cube.MakeLayerView( passIndex % cFaces, passIndex / cFaces );
            WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
            color.view = view.Get();
            color.loadOp = WGPULoadOp_Clear;
            color.storeOp = WGPUStoreOp_Store;
            WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
            descriptor.label = ToGpuString( "sky light" );
            descriptor.colorAttachmentCount = 1;
            descriptor.colorAttachments = &color;
            descriptor.timestampWrites = mGpu.TimePass( "sky light" );
            const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder, &descriptor ) );
            wgpuRenderPassEncoderSetPipeline( pass.Get(), pipeline );
            wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, light.mSkyGroup.Get(), 0, nullptr );
            // The instance is how the shader knows the face and the level.
            wgpuRenderPassEncoderDraw( pass.Get(), 3, 1, 0, passIndex );
            wgpuRenderPassEncoderEnd( pass.Get() );
        }
    };
    draw( light.mSpecular, mSpecular.Get() );
    draw( light.mDiffuse, mDiffuse.Get() );
}

void GpuSky::Draw( WGPURenderPassEncoder pass, const RenderView::SkyLight& light ) const
{
    wgpuRenderPassEncoderSetPipeline( pass, mBackground.Get() );
    wgpuRenderPassEncoderSetBindGroup( pass, 0, light.mSkyGroup.Get(), 0, nullptr );
    wgpuRenderPassEncoderDraw( pass, 3, 1, 0, 0 );
}
}
