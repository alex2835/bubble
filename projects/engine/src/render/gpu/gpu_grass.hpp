#pragma once
#include "bubble/render/gpu/gpu_buffer.hpp"
#include "bubble/render/gpu/renderer.hpp"

namespace bubble
{
// The renderer's grass: a draw a level of detail for each model with it, its
// blades worked out in grass.wgsl. All there is of it here is which tiles of
// the ground are in view and how many blades each has at its distance; the
// ground's height, drawn once from above, is a view's own
// (RenderView::GrassGround).
class GpuGrass
{
public:
    // The Gpu outlives it; the layouts are lit.wgsl's groups 0, 1 and 3.
    GpuGrass( Gpu& gpu,
              WGPUBindGroupLayout frame,
              WGPUBindGroupLayout objects,
              WGPUBindGroupLayout skyLight,
              u32 samples );
    ~GpuGrass();

    struct Seen
    {
        vec3 mEye{ 0.0f };
        // Whether a box in the world is in the view.
        const function<bool( vec3, vec3 )>& mInView;
        // How wide a pixel is a meter from the eye.
        f32 mPixel = 0;
        // Of the blades there would be: RendererOptions::mGrass.
        f32 mShare = 1;
    };

    // Before the frame's passes: the grounds that are new or changed drawn,
    // this frame's tiles written. How many blades that is.
    u64 Prepare( WGPUCommandEncoder encoder,
                 vector<RenderView::GrassGround>& grounds,
                 const RenderScene& scene,
                 const Seen& seen,
                 GpuAssets& assets );
    // In the surfaces' pass, lit.wgsl's groups 0, 1 and 3 set.
    void Draw( WGPURenderPassEncoder pass );

private:
    struct Uniforms;
    struct Chunk
    {
        vec2 mCorner{ 0.0f };
        u32 mSeed = 0;
        u32 mFirst = 0;
    };
    // A model's grass this frame; its buffers stay for the next.
    struct Field
    {
        GpuBuffer mUniforms;
        GpuBuffer mChunks;
        GpuBindGroupHandle mGroup;
        // Where each level's chunks end.
        array<u32, 3> mEnds{};
    };

    void DrawGround( WGPUCommandEncoder encoder,
                     RenderView::GrassGround& ground,
                     const GpuModel& model,
                     const mat4& world ) const;

    Gpu& mGpu;
    GpuShaderHandle mShader;
    GpuShaderHandle mGroundShader;
    GpuBindGroupLayoutHandle mLayout;
    GpuBindGroupLayoutHandle mGroundLayout;
    GpuRenderPipelineHandle mPipeline;
    GpuRenderPipelineHandle mGroundPipeline;
    // A chunk's blades, each level of detail after another.
    GpuBuffer mIndices;
    vector<Field> mFields;
    size_t mUsed = 0;
    array<vector<Chunk>, 3> mChunkData;
    vector<Chunk> mAllChunks;
};
}
