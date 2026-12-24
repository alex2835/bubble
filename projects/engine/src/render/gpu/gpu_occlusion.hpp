#pragma once
#include "bubble/render/gpu/gpu_buffer.hpp"
#include "bubble/render/gpu/renderer.hpp"

namespace bubble
{
// The ambient occlusion of a view: from the depth of its opaque surfaces,
// drawn first with BeginDepth, a map at half its size of how much of the
// light from all around reaches them, which lit.wgsl reads.
class GpuOcclusion
{
public:
    // The Gpu outlives it.
    explicit GpuOcclusion( Gpu& gpu );

    // The view's textures for a picture of `size`; none when it is not `on`.
    // Whether Map gives another texture than before.
    bool Fit( RenderView::Occlusion& occlusion, ivec2 size, bool on );
    // What the surfaces read: the view's map, or a texel of nothing.
    WGPUTextureView Map( const RenderView::Occlusion& occlusion ) const;

    // A pass that draws depth alone; End it when the surfaces are in.
    GpuRenderPassHandle BeginDepth( WGPUCommandEncoder encoder, const RenderView::Occlusion& occlusion ) const;
    // The map of that depth, seen through `projection`.
    void Draw( WGPUCommandEncoder encoder,
               const RenderView::Occlusion& occlusion,
               const mat4& projection,
               const PostProcess& effects );

private:
    struct Uniforms;

    Gpu& mGpu;
    GpuShaderHandle mShader;
    GpuBindGroupLayoutHandle mDepthLayout;
    GpuBindGroupLayoutHandle mRoughLayout;
    GpuRenderPipelineHandle mOcclusion;
    GpuRenderPipelineHandle mSmooth;
    GpuBuffer mUniforms;
    GpuTexture mNone;
};
}
