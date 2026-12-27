#include "gpu_occlusion.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/gpu_binding.hpp"
#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/gpu/shaders.hpp"
#include "bubble/types/algorithm.hpp"
#include "gpu_materials.hpp"

namespace bubble
{
struct GpuOcclusion::Uniforms
{
    vec2 mToView{ 1.0f };
    vec2 mDepth{ 0.0f };
    f32 mRadius = 1;
    f32 mStrength = 1;
    f32 mPixels = 1;
    f32 mPadding = 0;
};

namespace
{
// What stands near the radius counts for less and the smoothing evens out
// the darkest: the power XeGTAO found brings it back to a ray traced one.
constexpr f32 cAsTraced = 2.2f;
constexpr WGPUTextureFormat cMapFormat = WGPUTextureFormat_RG16Float;

GpuTexture MakeMap( const Gpu& gpu, ivec2 size, string_view label )
{
    return GpuTexture( gpu,
                       GpuTextureOptions{ .mSize = size,
                                          .mMips = 1,
                                          .mFormat = cMapFormat,
                                          .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                          .mLabel = label } );
}
}

GpuOcclusion::GpuOcclusion( Gpu& gpu ) : mGpu( gpu )
{
    static_assert( sizeof( Uniforms ) == 32 );
    mShader = CreateShader( gpu, EngineShader( "occlusion.wgsl" ), "occlusion.wgsl" );
    mDepthLayout = CreateLayout(
        gpu, "occlusion",
        vector<WGPUBindGroupLayoutEntry>{ BufferEntry( 0, WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform ),
                                          TextureEntry( 1, WGPUTextureSampleType_Depth ) } );
    mRoughLayout =
        CreateLayout( gpu, "smooth occlusion",
                      vector<WGPUBindGroupLayoutEntry>{ TextureEntry( 2, WGPUTextureSampleType_UnfilterableFloat ) } );
    const auto pipeline = [&]( string_view fragment, const GpuBindGroupLayoutHandle& layout ) {
        return CreateRenderPipeline( gpu, GpuPipelineOptions{ .mLabel = string( fragment ),
                                                              .mShader = mShader.Get(),
                                                              .mVertexEntry = "vs_main",
                                                              .mFragmentEntry = string( fragment ),
                                                              .mBindGroupLayouts = { layout.Get() },
                                                              .mVertexBuffers = {},
                                                              .mColorFormat = cMapFormat,
                                                              .mDepth = nullopt,
                                                              .mTopology = WGPUPrimitiveTopology_TriangleList,
                                                              .mCullMode = WGPUCullMode_None,
                                                              .mBlend = false } );
    };
    mOcclusion = pipeline( "fs_occlusion", mDepthLayout );
    mSmooth = pipeline( "fs_smooth", mRoughLayout );
    mUniforms = GpuBuffer( gpu, WGPUBufferUsage_Uniform, sizeof( Uniforms ), "occlusion" );
    mNone = MakeMap( gpu, ivec2( 1 ), "no occlusion" );
}

bool GpuOcclusion::Fit( RenderView::Occlusion& occlusion, ivec2 size, bool on )
{
    const bool had = static_cast<bool>( occlusion.mMap );
    if ( on ? had and occlusion.mDepth.Size() == size : not had )
        return false;
    occlusion = RenderView::Occlusion();
    if ( not on )
        return true;
    const ivec2 half = ( size + 1 ) / 2;
    occlusion.mDepth = GpuTexture(
        mGpu, GpuTextureOptions{ .mSize = size,
                                 .mMips = 1,
                                 .mFormat = cDepthFormat,
                                 .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                 .mLabel = "depth first" } );
    occlusion.mRough = MakeMap( mGpu, half, "rough occlusion" );
    occlusion.mMap = MakeMap( mGpu, half, "occlusion" );
    occlusion.mReadDepth = CreateGroup(
        mGpu, "occlusion", mDepthLayout.Get(),
        vector<WGPUBindGroupEntry>{ BufferBinding( 0, mUniforms ), TextureBinding( 1, occlusion.mDepth.View() ) } );
    occlusion.mReadRough = CreateGroup( mGpu, "smooth occlusion", mRoughLayout.Get(),
                                        vector<WGPUBindGroupEntry>{ TextureBinding( 2, occlusion.mRough.View() ) } );
    return true;
}

WGPUTextureView GpuOcclusion::Map( const RenderView::Occlusion& occlusion ) const
{
    return occlusion.mMap ? occlusion.mMap.View() : mNone.View();
}

GpuRenderPassHandle GpuOcclusion::BeginDepth( WGPUCommandEncoder encoder, const RenderView::Occlusion& occlusion ) const
{
    WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    depth.view = occlusion.mDepth.View();
    depth.depthLoadOp = WGPULoadOp_Clear;
    depth.depthStoreOp = WGPUStoreOp_Store;
    depth.depthClearValue = 0.0f;
    WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    descriptor.label = ToGpuString( "depth first" );
    descriptor.depthStencilAttachment = &depth;
    descriptor.timestampWrites = mGpu.TimePass( "depth first" );
    return GpuRenderPassHandle( wgpuCommandEncoderBeginRenderPass( encoder, &descriptor ) );
}

void GpuOcclusion::Draw( WGPUCommandEncoder encoder,
                         const RenderView::Occlusion& occlusion,
                         const mat4& projection,
                         const PostProcess& effects )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Occlusion" );
    mUniforms.Write(
        mGpu, 0,
        AsBytes( Uniforms{ .mToView = 1.0f / vec2( projection[0][0], projection[1][1] ),
                           // What is stored is ( z * [2][2] + [3][2] ) / -z.
                           .mDepth = vec2( projection[2][2], projection[3][2] ),
                           .mRadius = max( effects.mAmbientOcclusionRadius, 0.01f ),
                           .mStrength = effects.mAmbientOcclusion * cAsTraced,
                           .mPixels = static_cast<f32>( occlusion.mDepth.Size().y ) * 0.5f * projection[1][1],
                           .mPadding = 0 } ) );
    const auto draw = [&]( const GpuTexture& into, const GpuRenderPipelineHandle& pipeline,
                           const GpuBindGroupHandle& group ) {
        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        color.view = into.View();
        color.loadOp = WGPULoadOp_Clear;
        color.storeOp = WGPUStoreOp_Store;
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.label = ToGpuString( "occlusion" );
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &color;
        descriptor.timestampWrites = mGpu.TimePass( "occlusion" );
        const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder, &descriptor ) );
        wgpuRenderPassEncoderSetPipeline( pass.Get(), pipeline.Get() );
        wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, group.Get(), 0, nullptr );
        wgpuRenderPassEncoderDraw( pass.Get(), 3, 1, 0, 0 );
        wgpuRenderPassEncoderEnd( pass.Get() );
    };
    draw( occlusion.mRough, mOcclusion, occlusion.mReadDepth );
    draw( occlusion.mMap, mSmooth, occlusion.mReadRough );
}
}
