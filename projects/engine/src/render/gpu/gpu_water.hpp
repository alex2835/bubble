#pragma once
#include "bubble/render/gpu/gpu_buffer.hpp"
#include "bubble/render/gpu/renderer.hpp"

namespace bubble
{
// The renderer's water (water.wgsl): flat pieces drawn once all that is
// opaque is, looking at a copy of that picture. A frame with none in view
// pays nothing for it.
class GpuWater
{
public:
    // The Gpu outlives it; the layouts are lit.wgsl's groups 0, 1 and 3.
    // `samples` are of a pixel, in the passes it is between.
    GpuWater( Gpu& gpu,
              WGPUBindGroupLayout frame,
              WGPUBindGroupLayout objects,
              WGPUBindGroupLayout skyLight,
              u32 samples );
    ~GpuWater();

    // Before the frame's passes: the pieces `inView` - given a box in the
    // world - has. How many; with none the rest is not called.
    u32 Prepare( const RenderScene& scene, vec3 eye, const function<bool( vec3, vec3 )>& inView );
    // Between the surfaces' pass and one that goes on with it: `drawn` and
    // `depth` copied for the water to look at.
    void Copy( WGPUCommandEncoder encoder,
               RenderView::Water& water,
               const GpuTexture& drawn,
               const GpuTexture& depth,
               const mat4& projection );
    // In that second pass, where the depth is only read; with lit.wgsl's
    // groups 0, 1 and 3 set.
    void Draw( WGPURenderPassEncoder pass, const RenderView::Water& water );

private:
    struct Field;
    struct CopyUniforms;

    Gpu& mGpu;
    u32 mSamples;
    GpuShaderHandle mShader;
    GpuShaderHandle mCopyShader;
    GpuBindGroupLayoutHandle mLayout;
    GpuBindGroupLayoutHandle mCopyLayout;
    GpuRenderPipelineHandle mPipeline;
    GpuRenderPipelineHandle mCopyPipeline;
    GpuSamplerHandle mSampler;
    GpuBuffer mFields;
    GpuBuffer mCopyUniforms;
    vector<Field> mData;
};
}
