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
    // before. `fogVolume` is what the fog's light is looked up in.
    void Prepare( WGPUCommandEncoder encoder,
                  RenderView::SkyLight& light,
                  const RenderSky& sky,
                  const mat4& screenToDirection,
                  const FogData& fog,
                  f32 eyeHeight,
                  WGPUTextureView occlusionMap,
                  WGPUTextureView fogVolume,
                  OptRef<const RenderLight> sunMaybe );
    // In a pass with color and depth, before the surfaces.
    void Draw( WGPURenderPassEncoder pass, const RenderView::SkyLight& light ) const;

private:
    struct Uniforms;

    void Bake( WGPUCommandEncoder encoder, RenderView::SkyLight& light );
    // The air's textures, those of them the sun or the haze changed.
    void BakeAir( WGPUCommandEncoder encoder, RenderView::SkyLight& light, f32 sunUp, f32 haze );

    Gpu& mGpu;
    GpuShaderHandle mShader;
    GpuBindGroupLayoutHandle mLayout;
    GpuBindGroupLayoutHandle mLightLayout;
    GpuRenderPipelineHandle mBackground;
    GpuRenderPipelineHandle mSpecular;
    GpuRenderPipelineHandle mDiffuse;
    GpuSamplerHandle mSampler;
    GpuBuffer mUniforms;
    GpuShaderHandle mAirShader;
    GpuBindGroupLayoutHandle mAirLayout;
    GpuRenderPipelineHandle mAirThrough;
    GpuRenderPipelineHandle mAirAgain;
    GpuRenderPipelineHandle mAirView;
    GpuSamplerHandle mAirSampler;
    GpuBuffer mAirUniforms;
    // For a sky of colors.
    GpuTexture mNoAir;
};
}
