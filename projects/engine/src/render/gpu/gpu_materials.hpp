// Materials on the GPU: the renderer's own, not a header of its interface.
#pragma once
#include "bubble/assets/material_asset.hpp"
#include "bubble/assets/shader_asset.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/gpu_assets.hpp"
#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/material_layout.hpp"

namespace bubble
{
constexpr WGPUTextureFormat cHdrFormat = WGPUTextureFormat_RGBA16Float;
constexpr WGPUTextureFormat cDepthFormat = WGPUTextureFormat_Depth32Float;
// An impostor's pictures (gpu_impostors).
constexpr array<WGPUTextureFormat, 3> cImpostorFormats{ WGPUTextureFormat_RGBA8UnormSrgb, WGPUTextureFormat_RGBA8Unorm,
                                                        WGPUTextureFormat_R8Unorm };
// Depth is reversed: pushing a caster away from the light is a bias down.
constexpr GpuDepthOptions cShadowDepth{ .mFormat = cDepthFormat,
                                        .mCompare = WGPUCompareFunction_Greater,
                                        .mWrite = true,
                                        .mBias = -2,
                                        .mBiasSlopeScale = -2.0f };

// A material's shader on the GPU: its WGSL with the engine's lit.wgsl after
// it, what it declares, the layout of its bind group (group 2), and a
// pipeline for each way a material draws - opaque or transparent, one side
// or two, a mesh skinned or not -, and as a decal over a surface of one
// side or two.
class MaterialShader
{
public:
    enum class State : u8
    {
        // The GPU has not said whether it compiles.
        Waiting,
        Ready,
        Failed,
    };

    // Built at once, inside a GPU check. A user's waits for the check's
    // answer before it is drawn with: an invalid pipeline would lose the
    // whole frame. The engine's own is trusted meanwhile.
    MaterialShader( Gpu& gpu,
                    string_view source,
                    string_view label,
                    bool trusted,
                    WGPUBindGroupLayout frame,
                    WGPUBindGroupLayout objects,
                    WGPUBindGroupLayout skyLight,
                    WGPUBindGroupLayout shadowFrame,
                    u32 samples );

    // Takes the check's answer when it has come.
    State Poll();
    // Why it failed: its contract broken, or the GPU's message, the line in
    // its file.
    const string& Error() const { return mError; }
    const MaterialLayout& Layout() const { return mLayout; }
    // Whether what it draws may change with the time.
    bool Timed() const { return mTimed; }
    WGPUBindGroupLayout GroupLayout() const { return mGroupLayout.Get(); }
    WGPURenderPipeline Pipeline( bool transparent, bool doubleSided, bool skinned ) const;
    // Its pipelines for a cut-out material, made when the first asks: most
    // shaders have none. The engine's own are trusted, a user's wait for
    // their check as the shader did.
    State PollCutout();
    WGPURenderPipeline CutoutPipeline( bool doubleSided, bool skinned ) const
    {
        return mCutoutPipelines[( skinned ? 2 : 0 ) + ( doubleSided ? 1 : 0 )].Get();
    }
    // For a light's shadow map, or for the camera's depth.
    WGPURenderPipeline CutoutDepthPipeline( bool shadow, bool skinned ) const
    {
        return mCutoutDepthPipelines[( skinned ? 2 : 0 ) + ( shadow ? 1 : 0 )].Get();
    }
    // Its pipelines for an impostor's pictures, made when a model of its is
    // first taken: of its color, its shape, and the light through it.
    State PollImpostor();
    WGPURenderPipeline ImpostorPipeline( size_t kind, bool doubleSided ) const
    {
        return mImpostorPipelines[kind * 2 + ( doubleSided ? 1 : 0 )].Get();
    }
    WGPURenderPipeline DecalPipeline( bool doubleSided, bool skinned ) const
    {
        return mDecalPipelines[( skinned ? 2 : 0 ) + ( doubleSided ? 1 : 0 )].Get();
    }

private:
    State mState = State::Waiting;
    string mError;
    MaterialLayout mLayout;
    GpuShaderHandle mModule;
    GpuBindGroupLayoutHandle mGroupLayout;
    array<GpuRenderPipelineHandle, 8> mPipelines;
    array<GpuRenderPipelineHandle, 4> mDecalPipelines;
    opt<GpuCheck> mCheck;
    Gpu& mGpu;
    string mLabel;
    bool mTrusted = false;
    WGPUBindGroupLayout mFrameLayout = nullptr;
    WGPUBindGroupLayout mObjectsLayout = nullptr;
    WGPUBindGroupLayout mSkyLightLayout = nullptr;
    WGPUBindGroupLayout mShadowFrameLayout = nullptr;
    u32 mSamples = 1;
    bool mTimed = false;
    // Nothing until a cut-out material asks.
    opt<State> mCutoutStateMaybe;
    array<GpuRenderPipelineHandle, 4> mCutoutPipelines;
    array<GpuRenderPipelineHandle, 4> mCutoutDepthPipelines;
    opt<GpuCheck> mCutoutCheck;
    opt<State> mImpostorStateMaybe;
    array<GpuRenderPipelineHandle, 6> mImpostorPipelines;
    opt<GpuCheck> mImpostorCheck;
};

// A material as a draw takes it: a pipeline and its bind group.
struct GpuMaterial
{
    // Its shader's, which outlives it: a shader built again builds its
    // materials again.
    WGPURenderPipeline mPipeline = nullptr;
    // The same for a skinned mesh.
    WGPURenderPipeline mSkinnedPipeline = nullptr;
    // As a decal, over a surface of one side and of two, then over a skin of
    // one and of two.
    array<WGPURenderPipeline, 4> mDecalPipelines{};
    // A cut-out one's, for the shadow maps and the camera's depth, a mesh not
    // skinned and a skinned one; null for any other, whose depth is any
    // mesh's.
    array<WGPURenderPipeline, 2> mShadowPipelines{};
    array<WGPURenderPipeline, 2> mDepthPipelines{};
    bool mTransparent = false;
    bool mDoubleSided = false;
    bool mCutout = false;
    // What is cut out of it may change with the time: its shader asks for it.
    bool mTimed = false;
    // lit.wgsl's Object::bends.
    u32 mBends = 0;
    // Another each time one is built: what is made from it is made again.
    u32 mGeneration = 0;
    GpuBuffer mUniforms;
    GpuBindGroupHandle mGroup;
    // As a decal: its images end at their edges rather than go round, which
    // would draw a line of the far edge along each.
    GpuBindGroupHandle mDecalGroup;
};

// The renderer's materials: each built from its chain of bases, its shader
// and its textures, which it loads, and built again when any of them
// changes or a texture comes.
class GpuMaterials
{
public:
    // Everything given outlives it; `samples` are of a pixel, in the pass
    // materials draw in.
    GpuMaterials( Gpu& gpu,
                  AssetRegistry& assets,
                  GpuAssets& gpuAssets,
                  WGPUBindGroupLayout frame,
                  WGPUBindGroupLayout objects,
                  WGPUBindGroupLayout skyLight,
                  WGPUBindGroupLayout shadowFrame,
                  u32 samples );
    ~GpuMaterials();
    GpuMaterials( const GpuMaterials& ) = delete;
    GpuMaterials& operator=( const GpuMaterials& ) = delete;

    // Once a frame, before TryFor: what is asked again is looked at again.
    void BeginFrame();
    // What a mesh with `materialRef` draws with: the material when it and
    // everything it needs - its bases, its shader compiled, its textures -
    // have come, and nothing while they are on their way: a mesh not there
    // yet is seen less than one all white. The standard material for an
    // empty ref; the placeholder - glowing magenta - when it cannot be
    // drawn, the reason logged once. Good for the frame.
    OptRef<const GpuMaterial> TryFor( const AssetRef<MaterialAsset>& materialRef );
    // What draws an impostor's pictures of a mesh with a material TryFor gave
    // this frame, one for each of cImpostorFormats: not Ready until its shader
    // has compiled for that.
    MaterialShader::State PollImpostor( const AssetRef<MaterialAsset>& materialRef,
                                        array<WGPURenderPipeline, 3>& pipelines );

private:
    // An asset a material was built from, as it was then.
    struct Seen
    {
        AssetId mId;
        u32 mVersion = 0;
        bool mReady = false;
        friend bool operator==( const Seen&, const Seen& ) = default;
    };

    enum class Use : u8
    {
        // On its way still.
        Waiting,
        Own,
        Placeholder,
    };

    struct Entry
    {
        u64 mFrame = ~0ull;
        Use mUse = Use::Waiting;
        opt<GpuMaterial> mBuilt;
        vector<Seen> mSeen;
        string mLogged;
        // Held, so what it needs stays loaded - and loads.
        vector<AssetRef<MaterialAsset>> mChain;
        AssetRef<ShaderAsset> mShader;
        vector<AssetRef<TextureAsset>> mTextures;
    };

    struct ShaderCopy
    {
        u32 mVersion = 0;
        // Grows with every shader built: a material built from another
        // generation is built again.
        u32 mGeneration = 0;
        Scope<MaterialShader> mShader;
    };

    // How a material is drawn, besides its shader.
    struct Ways
    {
        bool mTransparent = false;
        bool mDoubleSided = false;
        f32 mCutout = 0;
        f32 mSway = 0;
        f32 mFlutter = 0;
    };

    void Resolve( Entry& entry, const AssetRef<MaterialAsset>& materialRef );
    void Fail( Entry& entry, const string& reason );
    ShaderCopy& ShaderFor( const AssetRef<ShaderAsset>& shaderRef );
    GpuMaterial Build( const MaterialShader& shader,
                       const vector<OptRef<const MaterialAsset>>& chain,
                       const vector<WGPUTextureView>& textures,
                       const Ways& ways );
    WGPUTextureView DefaultTexture( TextureDefault kind ) const;

    Gpu& mGpu;
    AssetRegistry& mAssets;
    GpuAssets& mGpuAssets;
    WGPUBindGroupLayout mFrameLayout;
    WGPUBindGroupLayout mObjectsLayout;
    WGPUBindGroupLayout mSkyLightLayout;
    WGPUBindGroupLayout mShadowFrameLayout;
    u32 mSamples = 1;
    u64 mFrame = 0;
    u32 mGenerations = 0;
    u32 mBuilt = 0;

    GpuSamplerHandle mSampler;
    GpuSamplerHandle mDecalSampler;
    GpuTexture mWhite;
    GpuTexture mBlack;
    GpuTexture mFlatNormal;
    Scope<MaterialShader> mStandardShader;
    GpuMaterial mStandard;
    GpuMaterial mPlaceholder;
    hmap<AssetId, ShaderCopy> mShaders;
    hmap<AssetId, Entry> mEntries;
};
}
