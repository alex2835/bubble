#pragma once
#include "bubble/render/gpu/gpu_assets.hpp"
#include "bubble/render/gpu/gpu_buffer.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/types/function.hpp"

namespace bubble
{
// The renderer's particles: a frame's, group by group from the farthest,
// each group's own from the farthest too, one draw call a texture's run.
class GpuParticles
{
public:
    // Everything given outlives it: the layouts of lit.wgsl's groups but the
    // material's. `samples` are of a pixel, in the pass Draw is in.
    GpuParticles( Gpu& gpu,
                  WGPUBindGroupLayout frame,
                  WGPUBindGroupLayout objects,
                  WGPUBindGroupLayout skyLight,
                  u32 samples );
    ~GpuParticles();

    // Before the frame's passes: what `inView` - given a box in the world -
    // has of the scene's, as `eye` sees them.
    void Prepare( const RenderScene& scene, vec3 eye, const function<bool( vec3, vec3 )>& inView, GpuAssets& assets );
    // Whether any of those fade before what is behind: Draw is to have it.
    bool Soft() const { return mSoft; }
    // After the surfaces, in their pass, with their groups: 2 is set anew.
    // `behind` is what GpuWater::Copy made of them, or null with
    // none Soft.
    void Draw( WGPURenderPassEncoder pass, WGPUTextureView behind );

private:
    struct Data;
    struct Batch
    {
        u32 mFirst = 0;
        u32 mCount = 0;
        WGPUTextureView mTexture = nullptr;
    };

    Gpu& mGpu;
    GpuShaderHandle mShader;
    GpuBindGroupLayoutHandle mLayout;
    GpuRenderPipelineHandle mPipeline;
    GpuSamplerHandle mSampler;
    GpuTexture mWhite;
    GpuBuffer mBuffer;
    // This frame's.
    vector<Data> mData;
    vector<Batch> mBatches;
    bool mSoft = false;
    hmap<WGPUTextureView, GpuBindGroupHandle> mGroups;
    vector<pair<f32, u32>> mOrder;
    vector<pair<f32, u32>> mWithin;
};
}
