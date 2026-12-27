// Models far off as pictures of themselves: the renderer's own, not a header
// of its interface.
#pragma once
#include "bubble/render/gpu/gpu_model.hpp"
#include "bubble/render/gpu/gpu_texture.hpp"
#include "gpu_materials.hpp"

namespace bubble
{
struct ModelAsset;

// A model as impostor.wgsl draws it. It draws as a mesh with a cut-out
// material does: `mMaterial` on GpuImpostors::Rectangle.
struct GpuImpostor
{
    GpuMaterial mMaterial;
    // The middle of the pictures in the model, and what is around it: half a
    // picture across and up, and half of what is seen into its depth.
    vec3 mCentre{ 0.0f };
    vec2 mHalf{ 0.0f };
    f32 mDepth = 0;
    // The model's units in a texel of a picture taken from the side.
    f32 mTexel = 0;
};

// Which of an impostor's pictures one sees who looks from `toward` - in the
// model's space, of unit length -, and how much of the second is over the
// first. Eight around the model at each of three heights.
struct ImpostorPictures
{
    u32 mFirst = 0;
    u32 mSecond = 0;
    f32 mShare = 0;
};
ImpostorPictures PicturesFrom( vec3 toward );
// The rectangle turned that way: its right and its up, in the model's space.
pair<vec3, vec3> RectangleFrom( vec3 toward );

// Takes models' pictures: each model with its materials once, when it is
// first asked for and all of it has come, and again when any of it changes.
class GpuImpostors
{
public:
    // The least of a model's triangles that make it worth a picture.
    static constexpr u32 cWorth = 600;

    // Everything given outlives it; the layouts are lit.wgsl's groups 0, 1
    // and 3, and group 0 of who draws depth alone; `samples` are of a pixel, in
    // the surfaces' pass.
    GpuImpostors( Gpu& gpu,
                  GpuMaterials& materials,
                  WGPUBindGroupLayout frame,
                  WGPUBindGroupLayout objects,
                  WGPUBindGroupLayout skyLight,
                  WGPUBindGroupLayout shadowFrame,
                  u32 samples );
    ~GpuImpostors();
    GpuImpostors( const GpuImpostors& ) = delete;
    GpuImpostors& operator=( const GpuImpostors& ) = delete;

    // Once a frame, before TryFor.
    void BeginFrame();
    // `frameFor` gives lit.wgsl's group 0 with this view and projection, seen
    // from this point, and stays so until what is drawn with it is submitted.
    // Nothing while it is not taken - one is, a frame -, and for a model that
    // is not worth one, is skinned or has something transparent. Good for the
    // frame.
    OptRef<const GpuImpostor> TryFor( const AssetRef<ModelAsset>& modelRef,
                                      const GpuModel& model,
                                      const vector<AssetRef<MaterialAsset>>& materials,
                                      const function<WGPUBindGroup( const mat4&, vec3 )>& frameFor );
    // Whether one asked for this frame is still to come.
    bool Waiting() const { return mWaiting; }
    const GpuModel& Rectangle() const { return mRectangle; }

private:
    struct Entry
    {
        AssetId mModel;
        vector<AssetId> mMaterials;
        // What it was taken of: the model's version, and each material's.
        vector<u32> mSeen;
        u64 mAsked = 0;
        // Nothing when it cannot be taken: not tried again while all is as it
        // was.
        opt<GpuImpostor> mTaken;
    };
    struct Part
    {
        const GpuMaterial& mMaterial;
        array<WGPURenderPipeline, 3> mPipelines{};
    };

    GpuImpostor Take( const ModelAsset& asset,
                      const GpuModel& model,
                      const vector<Part>& parts,
                      string_view label,
                      const function<WGPUBindGroup( const mat4&, vec3 )>& frameFor );

    Gpu& mGpu;
    GpuMaterials& mMaterials;
    GpuModel mRectangle;
    GpuShaderHandle mShader;
    GpuShaderHandle mShrink;
    GpuBindGroupLayoutHandle mLayout;
    GpuBindGroupLayoutHandle mObjectsLayout;
    GpuBindGroupLayoutHandle mShrinkLayout;
    WGPUBindGroupLayout mSceneObjects = nullptr;
    GpuRenderPipelineHandle mPipeline;
    GpuRenderPipelineHandle mShadowPipeline;
    GpuRenderPipelineHandle mDepthPipeline;
    // Into each of cImpostorFormats.
    array<GpuRenderPipelineHandle, 3> mShrinkPipelines;
    GpuSamplerHandle mSampler;
    // Entries stay where they are: what is drawn keeps links to them.
    vector<Scope<Entry>> mEntries;
    u64 mFrame = 0;
    u32 mTakes = 0;
    bool mTook = false;
    bool mWaiting = false;
};
}
