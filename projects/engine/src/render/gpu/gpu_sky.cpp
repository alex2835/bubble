#include "gpu_sky.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/gpu_binding.hpp"
#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/gpu/shaders.hpp"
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
    FogData mFog;
};

namespace
{
// Kept in step with sky.wgsl.
constexpr i32 cSpecularSize = 128;
constexpr u32 cSpecularLevels = 6;
constexpr i32 cDiffuseSize = 16;
constexpr u32 cFaces = 6;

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
    static_assert( sizeof( Uniforms ) == 176 );
    static_assert( offsetof( Uniforms, mHorizon ) == 80 );
    static_assert( offsetof( Uniforms, mSunRadiance ) == 128 );
    static_assert( offsetof( Uniforms, mFog ) == 144 );
    mShader =
        CreateShader( gpu, format( "{}\n{}", EngineShader( "sky.wgsl" ), EngineShader( "fog.wgsl" ) ), "sky.wgsl" );
    mLayout = CreateLayout(
        gpu, "sky",
        vector<WGPUBindGroupLayoutEntry>{ BufferEntry( 0, WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform ) } );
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
    mGroup = CreateGroup( gpu, "sky", mLayout.Get(), vector<WGPUBindGroupEntry>{ BufferBinding( 0, mUniforms ) } );
}

void GpuSky::Prepare( WGPUCommandEncoder encoder,
                      RenderView::SkyLight& light,
                      const RenderSky& sky,
                      const mat4& screenToDirection,
                      const FogData& fog,
                      f32 eyeHeight,
                      WGPUTextureView occlusionMap,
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
    const array<vec3, 3> colors{ sky.mZenith, sky.mHorizon, sky.mGround };
    if ( light.mDrawnOf != colors )
    {
        Bake( encoder, light );
        light.mDrawnOf = colors;
    }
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
            const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder, &descriptor ) );
            wgpuRenderPassEncoderSetPipeline( pass.Get(), pipeline );
            wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, mGroup.Get(), 0, nullptr );
            // The instance is how the shader knows the face and the level.
            wgpuRenderPassEncoderDraw( pass.Get(), 3, 1, 0, passIndex );
            wgpuRenderPassEncoderEnd( pass.Get() );
        }
    };
    draw( light.mSpecular, mSpecular.Get() );
    draw( light.mDiffuse, mDiffuse.Get() );
}

void GpuSky::Draw( WGPURenderPassEncoder pass ) const
{
    wgpuRenderPassEncoderSetPipeline( pass, mBackground.Get() );
    wgpuRenderPassEncoderSetBindGroup( pass, 0, mGroup.Get(), 0, nullptr );
    wgpuRenderPassEncoderDraw( pass, 3, 1, 0, 0 );
}
}
