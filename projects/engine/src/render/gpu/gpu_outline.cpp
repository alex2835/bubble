#include "gpu_outline.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/gpu_binding.hpp"
#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/gpu/shaders.hpp"

namespace bubble
{
struct GpuOutline::Uniforms
{
    vec4 mColor{ 1.0f };
    f32 mWidth = 1;
    array<f32, 3> mPadding{};
};

namespace
{
constexpr WGPUTextureFormat cMaskFormat = WGPUTextureFormat_R8Unorm;
}

GpuOutline::GpuOutline( Gpu& gpu,
                        WGPUShaderModule maskShader,
                        WGPUBindGroupLayout frame,
                        WGPUBindGroupLayout objects,
                        u32 samples )
    : mGpu( gpu ),
      mSamples( samples )
{
    mShader = CreateShader( gpu, EngineShader( "outline.wgsl" ), "outline.wgsl" );
    mLayout = CreateLayout(
        gpu, "outline",
        vector<WGPUBindGroupLayoutEntry>{ TextureEntry( 0, WGPUTextureSampleType_Float ),
                                          BufferEntry( 1, WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform ) } );
    for ( const bool skinned : { false, true } )
        mMasks[skinned ? 1 : 0] = CreateRenderPipeline(
            gpu, GpuPipelineOptions{
                     .mLabel = "outline mask",
                     .mShader = maskShader,
                     .mVertexEntry = skinned ? "vs_skinned" : "vs_main",
                     .mFragmentEntry = "fs_mask",
                     .mBindGroupLayouts = { frame, objects },
                     .mVertexBuffers = skinned ? vector<GpuVertexBufferLayout>{ ModelVertexLayout(), ModelSkinLayout() }
                                               : vector<GpuVertexBufferLayout>{ ModelVertexLayout() },
                     .mColorFormat = cMaskFormat,
                     .mDepth = nullopt,
                     .mTopology = WGPUPrimitiveTopology_TriangleList,
                     .mCullMode = WGPUCullMode_None,
                     .mBlend = false,
                     .mSamples = samples } );
    mUniforms = GpuBuffer( gpu, WGPUBufferUsage_Uniform, sizeof( Uniforms ), "outline" );
}

GpuRenderPassHandle GpuOutline::BeginMask( WGPUCommandEncoder encoder, RenderView::Outline& outline, ivec2 size )
{
    if ( not outline.mMask or outline.mMask.Size() != size )
    {
        const auto texture = [&]( u32 samples, WGPUTextureUsage usage ) {
            return GpuTexture( mGpu, GpuTextureOptions{ .mSize = size,
                                                        .mMips = 1,
                                                        .mFormat = cMaskFormat,
                                                        .mUsage = usage,
                                                        .mSamples = samples,
                                                        .mLabel = "outline mask" } );
        };
        if ( mSamples > 1 )
            outline.mSamples = texture( mSamples, WGPUTextureUsage_RenderAttachment );
        outline.mMask = texture( 1, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding );
        outline.mGroup = CreateGroup(
            mGpu, "outline", mLayout.Get(),
            vector<WGPUBindGroupEntry>{ TextureBinding( 0, outline.mMask.View() ), BufferBinding( 1, mUniforms ) } );
    }
    mUniforms.Write(
        mGpu, 0,
        AsBytes( Uniforms{ .mColor = ToLinear( outline.mColor ), .mWidth = outline.mWidth, .mPadding = {} } ) );
    WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    color.view = outline.mSamples ? outline.mSamples.View() : outline.mMask.View();
    color.resolveTarget = outline.mSamples ? outline.mMask.View() : nullptr;
    color.loadOp = WGPULoadOp_Clear;
    color.storeOp = outline.mSamples ? WGPUStoreOp_Discard : WGPUStoreOp_Store;
    WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    descriptor.label = ToGpuString( "outline mask" );
    descriptor.colorAttachmentCount = 1;
    descriptor.colorAttachments = &color;
    descriptor.timestampWrites = mGpu.TimePass( "outline mask" );
    return GpuRenderPassHandle( wgpuCommandEncoderBeginRenderPass( encoder, &descriptor ) );
}

void GpuOutline::Draw( WGPURenderPassEncoder pass, const RenderView::Outline& outline, WGPUTextureFormat format )
{
    GpuRenderPipelineHandle& pipeline = mLines[static_cast<u32>( format )];
    if ( not pipeline )
        pipeline = CreateRenderPipeline( mGpu, GpuPipelineOptions{ .mLabel = "outline",
                                                                   .mShader = mShader.Get(),
                                                                   .mVertexEntry = "vs_main",
                                                                   .mFragmentEntry = "fs_main",
                                                                   .mBindGroupLayouts = { mLayout.Get() },
                                                                   .mVertexBuffers = {},
                                                                   .mColorFormat = format,
                                                                   .mDepth = nullopt,
                                                                   .mTopology = WGPUPrimitiveTopology_TriangleList,
                                                                   .mCullMode = WGPUCullMode_None,
                                                                   .mBlend = true } );
    wgpuRenderPassEncoderSetPipeline( pass, pipeline.Get() );
    wgpuRenderPassEncoderSetBindGroup( pass, 0, outline.mGroup.Get(), 0, nullptr );
    wgpuRenderPassEncoderDraw( pass, 3, 1, 0, 0 );
}
}
