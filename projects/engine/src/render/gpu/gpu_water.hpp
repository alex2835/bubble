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
    // world - has. How many; with none and an eye not Under one the rest is
    // not called.
    u32 Prepare( const RenderScene& scene, vec3 eye, f32 near, const function<bool( vec3, vec3 )>& inView );
    // Whether that eye is in one of them.
    bool Under() const { return mUnder; }
    // Between the surfaces' pass and one that goes on with it: `drawn` and
    // `depth` copied for the water to look at.
    void Copy( WGPUCommandEncoder encoder,
               RenderView::Water& water,
               const GpuTexture& drawn,
               const GpuTexture& depth,
               const mat4& projection,
               bool picture );
    // In that second pass, where the depth is only read; with lit.wgsl's
    // groups 0, 1 and 3 set. Over it all, what an eye under it sees through.
    void Draw( WGPURenderPassEncoder pass, const RenderView::Water& water );

private:
    struct Field;
    struct CopyUniforms;
    struct Ring;

    Gpu& mGpu;
    u32 mSamples;
    GpuShaderHandle mShader;
    GpuShaderHandle mCopyShader;
    GpuBindGroupLayoutHandle mLayout;
    GpuBindGroupLayoutHandle mCopyLayout;
    GpuRenderPipelineHandle mPipeline;
    GpuRenderPipelineHandle mVeilPipeline;
    GpuRenderPipelineHandle mCopyPipeline;
    GpuSamplerHandle mSampler;
    GpuBuffer mFields;
    GpuBuffer mCopyUniforms;
    GpuBuffer mRings;
    // Those in view; after them the one the eye is under.
    vector<Field> mData;
    u32 mInView = 0;
    bool mUnder = false;
};
}
