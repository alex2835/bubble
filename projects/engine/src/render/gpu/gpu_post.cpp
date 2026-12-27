#include "gpu_post.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/gpu_binding.hpp"
#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/gpu/shaders.hpp"
#include "bubble/types/algorithm.hpp"
#include "gpu_materials.hpp"

namespace bubble
{
struct GpuPost::Uniforms
{
    f32 mExposure = 1;
    f32 mBloom = 0;
    f32 mThreshold = 1;
    f32 mContrast = 1;
    f32 mSaturation = 1;
    f32 mVignette = 0;
    array<f32, 2> mPadding{};
};

namespace
{
// Past this many halvings the glow is as wide as the picture.
constexpr u32 cMostLevels = 7;
constexpr i32 cSmallest = 4;
}

GpuPost::GpuPost( Gpu& gpu ) : mGpu( gpu )
{
    mShader = CreateShader( gpu, EngineShader( "post.wgsl" ), "post.wgsl" );
    vector<WGPUBindGroupLayoutEntry> entries{
        TextureEntry( 0, WGPUTextureSampleType_Float ), SamplerEntry( 1, WGPUSamplerBindingType_Filtering ),
        BufferEntry( 2, WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform )
    };
    mStepLayout = CreateLayout( gpu, "glow", entries );
    entries.push_back( TextureEntry( 3, WGPUTextureSampleType_Float ) );
    mPictureLayout = CreateLayout( gpu, "tonemap", entries );
    WGPUBindGroupLayoutEntry samples = TextureEntry( 4, WGPUTextureSampleType_UnfilterableFloat );
    samples.texture.multisampled = true;
    mSamplesLayout = CreateLayout( gpu, "samples", vector<WGPUBindGroupLayoutEntry>{ entries[2], samples } );
    mResolve = Pipeline( "fs_resolve", mSamplesLayout.Get(), cHdrFormat, false );
    mGlow = Pipeline( "fs_glow", mStepLayout.Get(), cHdrFormat, false );
    mSmaller = Pipeline( "fs_smaller", mStepLayout.Get(), cHdrFormat, false );
    mLarger = Pipeline( "fs_larger", mStepLayout.Get(), cHdrFormat, true );

    WGPUSamplerDescriptor sampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sampler.label = ToGpuString( "post" );
    sampler.magFilter = WGPUFilterMode_Linear;
    sampler.minFilter = WGPUFilterMode_Linear;
    mSampler = GpuSamplerHandle( wgpuDeviceCreateSampler( gpu.Device(), &sampler ) );
    mUniforms = GpuBuffer( gpu, WGPUBufferUsage_Uniform, sizeof( Uniforms ), "post" );
    mBlack = GpuTexture( gpu, GpuTextureOptions{ .mSize = ivec2( 1 ), .mMips = 1, .mLabel = "no glow" } );
    mBlack.Write( gpu, 0, AsBytes( array<u8, 4>{ 0, 0, 0, 255 } ) );
}

GpuRenderPipelineHandle GpuPost::Pipeline( string_view fragment,
                                           WGPUBindGroupLayout layout,
                                           WGPUTextureFormat format,
                                           bool blend ) const
{
    return CreateRenderPipeline( mGpu, GpuPipelineOptions{ .mLabel = string( fragment ),
                                                           .mShader = mShader.Get(),
                                                           .mVertexEntry = "vs_main",
                                                           .mFragmentEntry = string( fragment ),
                                                           .mBindGroupLayouts = { layout },
                                                           .mVertexBuffers = {},
                                                           .mColorFormat = format,
                                                           .mDepth = nullopt,
                                                           .mTopology = WGPUPrimitiveTopology_TriangleList,
                                                           .mCullMode = WGPUCullMode_None,
                                                           .mBlend = blend } );
}

void GpuPost::MakeGlow( RenderView::Post& post, const GpuTexture& hdr )
{
    const ivec2 half = glm::max( hdr.Size() / 2, ivec2( 1 ) );
    u32 levels = 1;
    while ( levels < cMostLevels and ( min( half.x, half.y ) >> levels ) >= cSmallest )
        ++levels;
    post.mGlow = GpuTexture(
        mGpu, GpuTextureOptions{ .mSize = half,
                                 .mMips = levels,
                                 .mFormat = cHdrFormat,
                                 .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                 .mLabel = "glow" } );
    const auto reading = [&]( WGPUTextureView view ) {
        return CreateGroup( mGpu, "glow", mStepLayout.Get(),
                            vector<WGPUBindGroupEntry>{ TextureBinding( 0, view ), SamplerBinding( 1, mSampler.Get() ),
                                                        BufferBinding( 2, mUniforms ) } );
    };
    post.mReadHdr = reading( hdr.View() );
    for ( u32 level = 0; level < levels; ++level )
    {
        const GpuTextureViewHandle& view = post.mLevels.emplace_back( post.mGlow.MakeLayerView( 0, level ) );
        post.mReadLevels.push_back( reading( view.Get() ) );
    }
}

void GpuPost::MakePicture( RenderView::Post& post, const GpuTexture& hdr, bool glow )
{
    post.mWithGlow = glow;
    post.mPicture = CreateGroup(
        mGpu, "tonemap", mPictureLayout.Get(),
        vector<WGPUBindGroupEntry>{ TextureBinding( 0, hdr.View() ), SamplerBinding( 1, mSampler.Get() ),
                                    BufferBinding( 2, mUniforms ),
                                    TextureBinding( 3, glow ? post.mLevels.front().Get() : mBlack.View() ) } );
}

void GpuPost::Prepare( WGPUCommandEncoder encoder,
                       RenderView::Post& post,
                       const GpuTexture& samples,
                       const GpuTexture& hdr,
                       const PostProcess& effects )
{
    const bool glow = effects.mBloom > 0.0f;
    mUniforms.Write( mGpu, 0,
                     AsBytes( Uniforms{ .mExposure = exp2( effects.mExposure ),
                                        .mBloom = max( effects.mBloom, 0.0f ),
                                        .mThreshold = max( effects.mBloomThreshold, 0.0f ),
                                        .mContrast = max( effects.mContrast, 0.0f ),
                                        .mSaturation = max( effects.mSaturation, 0.0f ),
                                        .mVignette = clamp( effects.mVignette, 0.0f, 1.0f ),
                                        .mPadding = {} } ) );
    const auto draw = [&]( WGPUTextureView into, WGPURenderPipeline pipeline, const GpuBindGroupHandle& from, bool over,
                           string_view label ) {
        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        color.view = into;
        color.loadOp = over ? WGPULoadOp_Load : WGPULoadOp_Clear;
        color.storeOp = WGPUStoreOp_Store;
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.label = ToGpuString( label );
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &color;
        descriptor.timestampWrites = mGpu.TimePass( label );
        const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder, &descriptor ) );
        wgpuRenderPassEncoderSetPipeline( pass.Get(), pipeline );
        wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, from.Get(), 0, nullptr );
        wgpuRenderPassEncoderDraw( pass.Get(), 3, 1, 0, 0 );
        wgpuRenderPassEncoderEnd( pass.Get() );
    };
    if ( samples )
    {
        if ( not post.mReadSamples )
            post.mReadSamples = CreateGroup(
                mGpu, "samples", mSamplesLayout.Get(),
                vector<WGPUBindGroupEntry>{ BufferBinding( 2, mUniforms ), TextureBinding( 4, samples.View() ) } );
        draw( hdr.View(), mResolve.Get(), post.mReadSamples, false, "resolve" );
    }
    if ( glow and not post.mGlow )
        MakeGlow( post, hdr );
    if ( not post.mPicture or post.mWithGlow != glow )
        MakePicture( post, hdr, glow );
    if ( not glow )
        return;

    BUBBLE_PROFILE_ZONE_NAMED( "Post: glow" );
    const u32 levels = static_cast<u32>( post.mLevels.size() );
    draw( post.mLevels[0].Get(), mGlow.Get(), post.mReadHdr, false, "glow" );
    for ( u32 level = 1; level < levels; ++level )
        draw( post.mLevels[level].Get(), mSmaller.Get(), post.mReadLevels[level - 1], false, "glow" );
    for ( u32 level = levels - 1; level-- > 0; )
        draw( post.mLevels[level].Get(), mLarger.Get(), post.mReadLevels[level + 1], true, "glow" );
}

void GpuPost::Draw( WGPURenderPassEncoder pass, const RenderView::Post& post, WGPUTextureFormat format )
{
    GpuRenderPipelineHandle& pipeline = mPicture[static_cast<u32>( format )];
    if ( not pipeline )
        pipeline = Pipeline( "fs_tonemap", mPictureLayout.Get(), format, false );
    wgpuRenderPassEncoderSetPipeline( pass, pipeline.Get() );
    wgpuRenderPassEncoderSetBindGroup( pass, 0, post.mPicture.Get(), 0, nullptr );
    wgpuRenderPassEncoderDraw( pass, 3, 1, 0, 0 );
}
}
