#pragma once
#include "bubble/render/gpu/gpu_buffer.hpp"
#include "bubble/render/gpu/renderer.hpp"

namespace bubble
{
// The line a view draws around the entities it has outlined
// (RenderView::SetOutlined): the renderer draws them into a mask with
// MaskPipeline, and Draw has the line of it over the finished picture.
class GpuOutline
{
public:
    // The Gpu outlives it, the shader of the mask - pick.wgsl - and the
    // layouts of its groups the call. `samples` are of a mask's pixel.
    GpuOutline( Gpu& gpu,
                WGPUShaderModule maskShader,
                WGPUBindGroupLayout frame,
                WGPUBindGroupLayout objects,
                u32 samples );

    // A pass that draws the mask, sized as the picture; End it when all that
    // is outlined is in.
    GpuRenderPassHandle BeginMask( WGPUCommandEncoder encoder, RenderView::Outline& outline, ivec2 size );
    WGPURenderPipeline MaskPipeline( bool skinned ) const { return mMasks[skinned ? 1 : 0].Get(); }

    // In a pass of the target's format alone, over the picture.
    void Draw( WGPURenderPassEncoder pass, const RenderView::Outline& outline, WGPUTextureFormat format );

private:
    struct Uniforms;

    Gpu& mGpu;
    u32 mSamples;
    GpuShaderHandle mShader;
    GpuBindGroupLayoutHandle mLayout;
    // A mesh not skinned, a skinned one.
    array<GpuRenderPipelineHandle, 2> mMasks;
    // By the target's format.
    hmap<u32, GpuRenderPipelineHandle> mLines;
    GpuBuffer mUniforms;
};
}
