#pragma once
#include "bubble/render/gpu/gpu_buffer.hpp"
#include "bubble/render/gpu/renderer.hpp"
#include "gpu_fog.hpp"

namespace bubble
{
// The renderer's sky: draws it behind a view's surfaces, and the cube maps
// it lights them with - a view's own (RenderView::SkyLight), drawn again
// only when the sky's colors change.
class GpuSky
{
public:
    // The Gpu outlives it; `samples` are of a pixel, in the pass Draw is in.
    GpuSky( Gpu& gpu, u32 samples );

    // The bind group a lit surface reads the cube maps from: lit.wgsl's
    // group 3.
    WGPUBindGroupLayout LightLayout() const { return mLightLayout.Get(); }

    // Before the frame's passes: what they need of `sky`, seen through a
    // camera `screenToDirection` undoes, with the sun when there is one, and
    // through the fog from the eye's height. `occlusionMap` goes into the
    // light's group beside the cube maps; for another, the group is emptied
    // before.
    void Prepare( WGPUCommandEncoder encoder,
                  RenderView::SkyLight& light,
                  const RenderSky& sky,
                  const mat4& screenToDirection,
                  const FogData& fog,
                  f32 eyeHeight,
                  WGPUTextureView occlusionMap,
                  OptRef<const RenderLight> sunMaybe );
    // In a pass with color and depth, before the surfaces.
    void Draw( WGPURenderPassEncoder pass ) const;

private:
    struct Uniforms;

    void Bake( WGPUCommandEncoder encoder, RenderView::SkyLight& light );

    Gpu& mGpu;
    GpuShaderHandle mShader;
    GpuBindGroupLayoutHandle mLayout;
    GpuBindGroupLayoutHandle mLightLayout;
    GpuRenderPipelineHandle mBackground;
    GpuRenderPipelineHandle mSpecular;
    GpuRenderPipelineHandle mDiffuse;
    GpuSamplerHandle mSampler;
    GpuBuffer mUniforms;
    GpuBindGroupHandle mGroup;
};
}
