#pragma once
#include "bubble/render/gpu/gpu_buffer.hpp"
#include "bubble/render/gpu/renderer.hpp"

namespace bubble
{
// What the renderer does with a drawn picture before the screen has it: the
// glow around bright things, exposure and the rest of a world's
// PostProcess, tonemapping. The smaller pictures the glow is made of are a
// view's own (RenderView::Post).
class GpuPost
{
public:
    // The Gpu outlives it.
    explicit GpuPost( Gpu& gpu );

    // Once `samples` are drawn - empty when `hdr` itself was -: `hdr` of
    // them, and the glow, when `effects` have one. `post` is made
    // for this `hdr`; a view of another size begins with an empty one.
    void Prepare( WGPUCommandEncoder encoder,
                  RenderView::Post& post,
                  const GpuTexture& samples,
                  const GpuTexture& hdr,
                  const PostProcess& effects );
    // In a pass of the target's format alone: the picture over all of it.
    void Draw( WGPURenderPassEncoder pass, const RenderView::Post& post, WGPUTextureFormat format );

private:
    struct Uniforms;

    void MakeGlow( RenderView::Post& post, const GpuTexture& hdr );
    void MakePicture( RenderView::Post& post, const GpuTexture& hdr, bool glow );
    GpuRenderPipelineHandle Pipeline( string_view fragment,
                                      WGPUBindGroupLayout layout,
                                      WGPUTextureFormat format,
                                      bool blend ) const;

    Gpu& mGpu;
    GpuShaderHandle mShader;
    GpuBindGroupLayoutHandle mSamplesLayout;
    GpuRenderPipelineHandle mResolve;
    // A step of the glow: a picture to look up; the last: the glow with it.
    GpuBindGroupLayoutHandle mStepLayout;
    GpuBindGroupLayoutHandle mPictureLayout;
    GpuRenderPipelineHandle mGlow;
    GpuRenderPipelineHandle mSmaller;
    GpuRenderPipelineHandle mLarger;
    // By the target's format.
    hmap<u32, GpuRenderPipelineHandle> mPicture;
    GpuSamplerHandle mSampler;
    GpuBuffer mUniforms;
    // For a view with no glow.
    GpuTexture mBlack;
};
}
