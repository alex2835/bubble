#pragma once
#include "bubble/render/gpu/gpu_buffer.hpp"
#include "bubble/render/gpu/gpu_texture.hpp"
#include "bubble/types/matrix.hpp"

namespace bubble
{
// The light the fog before the eye sends to it (fog_volume.wgsl), worked out
// before a view's surfaces, which look it up. One for every view: each is
// drawn whole before the next.
class GpuFogVolume
{
public:
    // How far it goes, in meters: past it the sun's glow has no shadows, and
    // the lamps' none at all.
    static constexpr f32 cRange = 120.0f;

    // The Gpu outlives it; the layouts are lit.wgsl's groups 0 and 1.
    GpuFogVolume( Gpu& gpu, WGPUBindGroupLayout frame, WGPUBindGroupLayout objects );

    // Makes its texture at the first need of it, and says whether it did.
    bool Fit( bool on );
    // What is looked up: a cell of no light until there is a texture.
    WGPUTextureView View() const { return mAir ? mAir.View() : mNone.View(); }
    // For the group its own work reads the frame from: it cannot look up
    // what it writes.
    WGPUTextureView None() const { return mNone.View(); }
    WGPUSampler Sampler() const { return mSampler.Get(); }

    // Once the shadow maps are drawn. `screenToDirection` undoes the camera,
    // `lampGlow` is Fog's.
    void Draw( WGPUCommandEncoder encoder,
               WGPUBindGroup frame,
               WGPUBindGroup objects,
               const mat4& screenToDirection,
               f32 lampGlow );

private:
    struct Uniforms;

    Gpu& mGpu;
    GpuShaderHandle mShader;
    GpuBindGroupLayoutHandle mLayout;
    GpuComputePipelineHandle mPipeline;
    GpuSamplerHandle mSampler;
    GpuBuffer mUniforms;
    GpuTexture mNone;
    GpuTexture mAir;
    GpuBindGroupHandle mGroup;
};
}
