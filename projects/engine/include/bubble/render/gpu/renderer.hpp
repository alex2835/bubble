#pragma once
#include "bubble/core/color.hpp"
#include "bubble/render/gpu/gpu_assets.hpp"
#include "bubble/render/gpu/gpu_buffer.hpp"
#include "bubble/render/gpu/gpu_texture.hpp"
#include "bubble/render/light_grid.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/ui/ui.hpp"

namespace bubble
{
// Where a view is drawn: the window's surface for the frame, a texture of
// the editor's.
struct RenderTarget
{
    WGPUTextureView mView = nullptr;
    ivec2 mSize{ 0 };
    // The view's format: the last pass is made for it.
    WGPUTextureFormat mFormat = WGPUTextureFormat_Undefined;
};

struct RendererOptions
{
    // For a scene with none of its own.
    Sky mSky;
    u32 mShadowMapSize = 2048;
    // The slices of the camera's view the sun's shadows are drawn in, each
    // with a map of its own (shadow_views.hpp).
    u32 mShadowCascades = 4;
    // The lamps that have shadows at most, the nearest first - those behind
    // the eye count too, so to turn changes nothing; the farthest of them go
    // over to none by and by -, and their maps' sizes: a layer a spot light,
    // six a point light. The maps grow as they are needed, and are drawn
    // anew only when what is in them changes.
    u32 mSpotShadows = 32;
    u32 mSpotShadowMapSize = 1024;
    u32 mPointShadows = 8;
    u32 mPointShadowMapSize = 512;
    // How far, in pixels, a level of detail may stray from the full mesh
    // on screen: the coarsest that keeps within it is drawn.
    f32 mLodPixels = 1.0f;
    // A scatter's heavy model is a picture of itself from where a texel of
    // the picture is no larger than this many pixels; 0, never.
    f32 mImpostorPixels = 1.5f;
    // Samples of a pixel, which smooth the edges of what is drawn: 4, or 1
    // for none of it - what every GPU has.
    u32 mSamples = 4;
    // Whether a scene's PostProcess may have its ambient occlusion: off, it
    // is cheaper.
    bool mAmbientOcclusion = true;
    // Whether fog that glows has shafts of light in it: off, it is cheaper,
    // the sun's glow has no shadows and the lamps' is not there.
    bool mLightShafts = true;
    // Of the blades grass has: fewer are wider, 0 is none.
    f32 mGrass = 1.0f;

    friend bool operator==( const RendererOptions&, const RendererOptions& ) = default;
};

// What the last Draw drew: for tests, and the editor's overlay.
struct RenderStats
{
    // The items whose model has come.
    u32 mItems = 0;
    // Those in the camera's view.
    u32 mVisible = 0;
    // Of these, those that are pictures of themselves, or on their way to it.
    u32 mImpostors = 0;
    // The camera's draw calls, the instances they drew, and their
    // triangles.
    u32 mDrawCalls = 0;
    u32 mInstances = 0;
    u64 mTriangles = 0;
    u32 mShadowDrawCalls = 0;
    // The layers of the shadow maps looked up: cascades, spot lights, six a
    // point light. And those of them drawn, the rest being as they were.
    u32 mShadowViews = 0;
    u32 mShadowViewsDrawn = 0;
    // Whether the fog's light was worked out with its shadows.
    bool mLightShafts = false;
    // Blades of grass sent to the GPU, those among them it finds no ground
    // for as well.
    u64 mGrassBlades = 0;
    // Pieces of water in the view; with none the picture is drawn in one pass.
    u32 mWaters = 0;
    // A decal over a model's mesh, a call each.
    u32 mDecalDrawCalls = 0;
    // Models and meshes not drawn yet, what they need on its way: a file
    // loading, a shader compiling. None, and the picture is whole.
    u32 mLoading = 0;
};

class GpuFogVolume;
class GpuGrass;
class GpuImpostors;
class GpuMaterials;
class GpuOcclusion;
class GpuOutline;
class GpuParticles;
class GpuPost;
class GpuSky;
class GpuWater;
struct ShadowView;
struct GpuMaterial;

// One place a world is seen from, drawn each frame: the game's window, the
// editor's viewport, a material's preview. What lasts from one of its
// frames to the next - targets of its size, the level each of its meshes
// was at, a pick on its way, what it drew - is its own, so views drawn in
// one frame, of one world or of several, never disturb each other. Made
// before the renderer draws it, gone before the Gpu.
class RenderView
{
public:
    RenderView();
    ~RenderView();
    RenderView( const RenderView& ) = delete;
    RenderView& operator=( const RenderView& ) = delete;

    // Asks which entity the next Draw of this view shows at `pixel` of its
    // target, from the top left: TryPicked gives it once it has come back
    // from the GPU - when the GPU has drawn that frame: a frame or so later
    // on a real one, more on a slow one. A new ask drops one still on its
    // way.
    void Pick( ivec2 pixel );
    // The entity asked for, once: Entity::Null where nothing was drawn;
    // nothing while it has not come back.
    opt<Entity> TryPicked();

    const RenderStats& Stats() const { return mStats; }

    // Behind everything in this view instead of the sky, which lights it all
    // the same - an editor's thumbnails on a neutral grey -; none, the sky.
    void SetBackground( opt<Color> backgroundMaybe ) { mBackgroundMaybe = backgroundMaybe; }

    // The surfaces drawn at this share of the target's sides and stretched
    // over it, the screen's UI at its own size still: below 1 for a GPU that
    // is too slow for the display, over 1 for a finer picture.
    void SetScale( f32 scale ) { mScale = scale; }

    // What is out of the view made ready as well, and counted in mLoading:
    // a level's first frames, so that turning about finds everything there.
    void SetPreload( bool on ) { mPreload = on; }

    // A line around these entities' models as one, over the picture and
    // through what stands before them: an editor's selection. Until set
    // otherwise; none, no line.
    void SetOutlined( vector<Entity> entities, Color color, f32 width = 2.0f )
    {
        mOutline.mEntities = std::move( entities );
        mOutline.mColor = color;
        mOutline.mWidth = width;
    }

    // What the view outlines, and where they are in it (gpu_outline).
    struct Outline
    {
        vector<Entity> mEntities;
        Color mColor;
        f32 mWidth = 2;
        GpuTexture mSamples;
        GpuTexture mMask;
        GpuBindGroupHandle mGroup;
    };

    // What the view's surfaces are lit with from its sky: gpu_sky's.
    struct SkyLight
    {
        GpuTexture mSpecular;
        GpuTexture mDiffuse;
        GpuBindGroupHandle mGroup;
        // The sky they were drawn of: its colors, the way to its sun and
        // that sun's radiance above the air and under it.
        opt<array<vec3, 6>> mDrawnOf;
        // Its air (atmosphere.wgsl), when it has one: what comes through it,
        // what goes on in it, and how it looks; of which haze and height of
        // the sun.
        GpuTexture mAirThrough;
        GpuTexture mAirAgain;
        GpuTexture mAirView;
        opt<f32> mAirHaze;
        opt<f32> mAirSunUp;
        // What the sky is drawn with.
        GpuBindGroupHandle mSkyGroup;
        WGPUTextureView mFogVolume = nullptr;
    };

    // Where less of the light from all around gets (gpu_occlusion): the
    // depth of the opaque surfaces drawn ahead of them, and the map made of
    // it at half the size. Empty while the view has none.
    struct Occlusion
    {
        GpuTexture mDepth;
        GpuTexture mRough;
        GpuTexture mMap;
        GpuBindGroupHandle mReadDepth;
        GpuBindGroupHandle mReadRough;
    };

    // The ground under a model's grass, seen from above (gpu_grass): what it
    // was drawn of, its box in the world and its height across it.
    struct GrassGround
    {
        Entity mEntity;
        AssetRef<ModelAsset> mModel;
        u32 mVersion = 0;
        mat4 mWorld{ 1.0f };
        vec3 mLow{ 0.0f };
        vec3 mSize{ 0.0f };
        GpuTexture mHeights;
    };

    // What its picture goes through on its way to the target (gpu_post):
    // the glow at half its size and on down, a level each.
    struct Post
    {
        GpuTexture mGlow;
        vector<GpuTextureViewHandle> mLevels;
        GpuBindGroupHandle mReadSamples;
        // What a step of the glow looks up: the picture, a level.
        GpuBindGroupHandle mReadHdr;
        vector<GpuBindGroupHandle> mReadLevels;
        GpuBindGroupHandle mPicture;
        bool mWithGlow = false;
    };

    // A pick on its way back from the GPU: shared with the map's callback.
    // The picture before the water, which it looks at: made for the first
    // that is in view.
    struct Water
    {
        GpuTexture mBehind;
    };

    struct PickState;

private:
    friend class Renderer;

    // A mesh's level the frames before: a mesh grows coarser only once its
    // error is well within the limit, so one at the limit does not flicker.
    struct LodChoice
    {
        u32 mLod = 0;
        u64 mFrame = 0;
    };

    opt<Color> mBackgroundMaybe;
    f32 mScale = 1.0f;
    bool mPreload = false;
    // Sized to the view's target, times its scale: what surfaces are drawn into, several
    // samples a pixel, and the picture they make; with one sample the
    // picture alone.
    GpuTexture mSamples;
    GpuTexture mHdr;
    GpuTexture mDepth;
    Post mPost;
    Outline mOutline;
    SkyLight mSkyLight;
    Occlusion mOcclusion;
    vector<GrassGround> mGrass;
    Water mWater;
    // Made at the first pick.
    GpuTexture mPickIds;
    GpuTexture mPickDepth;
    opt<ivec2> mPickWanted;
    GpuBuffer mPickBuffer;
    Ref<PickState> mPicking;
    hmap<u64, LodChoice> mLods;
    u64 mFrames = 0;
    RenderStats mStats;
};

// Draws what a world gathered - its RenderScene - as one camera sees it,
// into a view's target: the first shadowed directional light's cascades and the
// nearest shadowed lamps' views, the sky, the
// opaque surfaces in linear light (rgba16float, depth reversed), the decals
// that lie on them, the transparent ones over them from the farthest, the particles, the debug
// drawing's lines,
// each pixel of several samples, then the world's post processing - glow,
// exposure - and tonemapping into the target. Models come as GpuAssets has them - one
// still loading is not drawn yet - and each mesh with its material, which
// loads what it needs from the registry. What is out of view is not drawn,
// each mesh at the level of detail its size on screen needs, and meshes
// alike - model, mesh, level, material - in one call. One a process, after
// the Gpu, beside the registry; each Draw is submitted whole, so views
// follow one another on the GPU as they were drawn.
class Renderer
{
public:
    // The Gpu and the registry outlive it.
    Renderer( Gpu& gpu, AssetRegistry& assets, RendererOptions options = {} );
    ~Renderer();
    Renderer( const Renderer& ) = delete;
    Renderer& operator=( const Renderer& ) = delete;

    // With `uiMaybe`, its world canvases among the surfaces and its screen
    // canvases over the picture.
    void Draw( RenderView& view,
               const RenderScene& scene,
               const RenderCamera& camera,
               const RenderTarget& target,
               OptRef<const UiScene> uiMaybe = nullopt );

    // From the next Draw on, all but mSamples - every pipeline is made for
    // its samples: another is a logic_error, and a renderer made anew.
    void SetOptions( const RendererOptions& options );
    const RendererOptions& Options() const { return mOptions; }

    GpuAssets& Assets() { return mAssets; }

    // The shaders' own layouts, kept in step with lit.wgsl.
    struct FrameUniforms;
    struct LightData;
    struct ObjectData;
    struct SkyZoneData;
    struct ShadowViewData;
    struct DecalData;
    // An item whose model has come, as this frame takes it.
    struct Item;
    struct LineVertex;
    struct UiVertex;

private:
    // A run of UI quads drawn with one texture: its vertices, and whether
    // its canvas is in the world.
    struct UiBatch
    {
        u32 mFirst = 0;
        u32 mCount = 0;
        WGPUTextureView mTexture = nullptr;
        bool mWorld = false;
    };
    struct DrawCall
    {
        const GpuModel& mModel;
        const GpuMaterial& mMaterial;
        u32 mMesh = 0;
        u32 mLod = 0;
        u32 mItem = 0;
        // From the camera to the item, squared: transparent ones are drawn
        // from the farthest.
        f32 mDistance = 0;
        // Its mesh's: drawn through the skinned pipelines.
        bool mSkinned = false;
        // How much of it has given way to its impostor.
        f32 mGone = 0;
        // An impostor's: which of mImpostorData it is.
        u32 mImpostor = ~0u;
    };

    // Draws in a row that are one call: instances from `mFirstInstance` on.
    struct Batch
    {
        size_t mDraw = 0;
        u32 mFirstInstance = 0;
        u32 mInstances = 0;
    };

    // A mesh drawn once more for a decal that lies on it, no farther than
    // the decal's own part of the picture.
    struct DecalDraw
    {
        const GpuMaterial& mMaterial;
        // Of mDraws, and where its object is.
        size_t mDraw = 0;
        u32 mObject = 0;
        ivec2 mMin{ 0 };
        ivec2 mMax{ 0 };
    };

    // What a light has of the shadow views, one after another, and how much
    // of its shadow is there: less than all for the farthest of those that
    // have one.
    struct LightShadow
    {
        u32 mFirst = 0;
        u32 mCount = 0;
        f32 mShare = 1;
    };
    // A shadow map's layer this frame: who looks, and what it draws.
    enum class ShadowKind : u8
    {
        Sun,
        Spot,
        Point,
    };
    // What a layer holds from the frames before: the print of what was drawn
    // into it - 0, nothing -, and the last Draw that looked it up.
    struct ShadowLayer
    {
        GpuTextureViewHandle mView;
        u64 mPrint = 0;
        u64 mUsed = 0;
    };
    // The layers of one kind's views, one size for all.
    struct ShadowMap
    {
        u32 mSize = 0;
        u32 mMost = 0;
        string_view mLabel;
        GpuTexture mTexture;
        vector<ShadowLayer> mLayers;
    };
    struct ShadowPass
    {
        mat4 mViewProjection{ 1.0f };
        ShadowKind mKind = ShadowKind::Sun;
        u32 mLayer = 0;
        // The light's own entity, whose model it shines out of.
        Entity mExcept;
        // Of the scene's lights.
        u32 mLight = 0;
        // Where the light is; with 0 in w, the way to it.
        vec4 mFrom{ 0.0f };
        // Of the view and all that it draws: the same, and so is its map.
        u64 mPrint = 0;
        // Its layer has it already.
        bool mKept = false;
        vector<DrawCall> mDraws;
        vector<u32> mOrder;
        vector<Batch> mBatches;
    };

    // The shadow maps and what is told of their views, as the options say.
    void MakeShadowMaps();
    // What each light has of shadow views this frame, and their passes.
    void ChooseShadows( const RenderScene& scene, const RenderCamera& camera, f32 aspect, const mat4& seen );
    void AddShadow( const ShadowView& shadow, ShadowKind kind, const RenderScene& scene, u32 light );
    // Makes a map with as many layers, and says whether it had fewer.
    bool FitLayers( ShadowMap& map, u32 layers );
    // One draw more for a shadow, `print` its own.
    static void Cast( ShadowPass& shadow, const DrawCall& draw, u64 print );
    // Of all that shows of a draw in a shadow map.
    u64 PrintOf( const DrawCall& draw, span<const byte> wind, f32 time ) const;
    // Gives each view its layer, one that holds what it draws if there is:
    // says whether a map was made anew.
    bool PlaceShadows( span<ShadowPass> shadows );
    void Resize( RenderView& view, ivec2 size );
    void Collect( const RenderScene& scene, vec3 eye );
    // What is near enough of the scene's scatters, an item each.
    void CollectScatters( const RenderScene& scene, vec3 eye );
    void CollectSkyZones( const RenderScene& scene );
    // The scene's decals in view and what they lie on, of mDraws in order:
    // their objects go to the object data.
    void CollectDecals( RenderView& view, const RenderScene& scene, const mat4& viewProjection, ivec2 size );
    // In the surfaces' pass, between the opaque and the transparent.
    void DrawDecals( WGPURenderPassEncoder pass, ivec2 size ) const;
    // How much of an item its impostor has taken over, seen from there: 0
    // where there is none.
    f32 ImpostorShare( const Item& item, vec3 eye, f32 pixelsAtOne ) const;
    // Its impostor turned to who looks from there - `from` with 0 in w is the
    // way to them -, and how much of it is there.
    DrawCall ImpostorOf( const Item& item, u32 at, vec4 from, f32 share );
    u32 LodOf( RenderView& view, const Item& item, u32 mesh, vec3 eye, f32 pixelsAtOne );
    // The draws in order and as calls: the opaque grouped by pipeline,
    // material, model, mesh and level, one call for each run alike; the
    // transparent after, the farthest first, a call each. Instances go to
    // the object data in the order they are drawn.
    void Order( const vector<DrawCall>& draws, vector<u32>& order, vector<Batch>& batches, bool shadow );
    // Its item's, with what its material says of it.
    ObjectData ObjectOf( const DrawCall& draw ) const;
    // Its material's pipeline for its kind of mesh.
    static WGPURenderPipeline PipelineOf( const DrawCall& draw );
    // Grows a storage buffer to hold `bytes`, and says whether it did - its
    // bind group is made again then.
    bool Fit( GpuBuffer& buffer, u64 bytes, string_view label, WGPUBufferUsage usage = WGPUBufferUsage_Storage );
    // What the view outlines into its mask: the draws of `mOutlined`.
    void EncodeOutline( RenderView& view, WGPUCommandEncoder encoder, ivec2 size );
    void EncodePick( RenderView& view, WGPUCommandEncoder encoder, ivec2 size );
    // The UI's vertices and canvases written, its batches made.
    void PrepareUi( const UiScene& ui, const mat4& viewProjection, ivec2 size );
    void DrawUi( WGPURenderPassEncoder pass, bool world, WGPURenderPipeline pipeline );
    WGPURenderPipeline UiScreenFor( WGPUTextureFormat format );
    void MakeBindGroups();

    Gpu& mGpu;
    GpuAssets mAssets;
    RendererOptions mOptions;

    GpuShaderHandle mShadow;
    GpuShaderHandle mLines;
    GpuShaderHandle mPick;
    GpuShaderHandle mUi;
    GpuBindGroupLayoutHandle mFrameLayout;
    GpuBindGroupLayoutHandle mObjectsLayout;
    GpuBindGroupLayoutHandle mShadowFrameLayout;
    GpuBindGroupLayoutHandle mUiCanvasLayout;
    GpuBindGroupLayoutHandle mUiImageLayout;
    GpuRenderPipelineHandle mUiWorldPipeline;
    hmap<u32, GpuRenderPipelineHandle> mUiScreenPipelines;
    GpuSamplerHandle mUiSampler;
    GpuTexture mUiWhite;
    GpuBuffer mUiCanvases;
    GpuBuffer mUiVertices;
    GpuBindGroupHandle mUiCanvasGroup;
    // This frame's: one for each texture the UI draws with.
    hmap<WGPUTextureView, GpuBindGroupHandle> mUiImageGroups;
    vector<UiVertex> mUiVertexData;
    vector<mat4> mUiCanvasData;
    vector<UiBatch> mUiBatches;
    // A mesh not skinned, a skinned one.
    array<GpuRenderPipelineHandle, 2> mShadowPipelines;
    // The opaque surfaces' depth alone, as mPickPipelines are.
    array<GpuRenderPipelineHandle, 4> mDepthPipelines;
    GpuRenderPipelineHandle mLinePipeline;
    // One side, two sides; then the same for a skinned mesh.
    array<GpuRenderPipelineHandle, 4> mPickPipelines;

    GpuSamplerHandle mShadowSampler;
    // By ShadowKind.
    array<ShadowMap, 3> mShadowMaps;
    GpuBuffer mFrame;
    // The views' matrices as the passes take them, each at an offset - the
    // camera's after them all -, and as the surfaces look them up.
    GpuBuffer mShadowFrame;
    GpuBuffer mShadowViews;
    GpuBuffer mLights;
    GpuBuffer mLightBits;
    GpuBuffer mObjects;
    GpuBuffer mSkins;
    GpuBuffer mSkyZones;
    GpuBuffer mDecals;
    GpuBindGroupHandle mFrameGroup;
    // The same without the fog volume, for what works that out.
    GpuBindGroupHandle mFogFrameGroup;
    // The frame as an impostor's pictures are taken: no wind, no time.
    GpuBuffer mImpostorFrame;
    GpuBindGroupHandle mImpostorFrameGroup;
    GpuBindGroupHandle mShadowFrameGroup;
    GpuBindGroupHandle mObjectsGroup;

    GpuBuffer mLineVertices;

    Scope<GpuFogVolume> mFogVolume;
    Scope<GpuSky> mSky;
    Scope<GpuParticles> mParticles;
    Scope<GpuGrass> mGrass;
    Scope<GpuWater> mWater;
    Scope<GpuPost> mPost;
    Scope<GpuOcclusion> mOcclusion;
    Scope<GpuOutline> mOutline;
    // After the layouts it builds its pipelines with.
    Scope<GpuMaterials> mMaterials;
    Scope<GpuImpostors> mImpostors;

    // This frame's, kept for their room.
    vector<Item> mItems;
    // What the scatters' items are of: one for each of their models.
    vector<RenderItem> mScattered;
    vector<ObjectData> mObjectData;
    // Those of this frame's impostors, each way one is looked at.
    vector<ObjectData> mImpostorData;
    vector<mat4> mSkinData;
    vector<LightData> mLightData;
    LightGrid mLightGrid;
    vector<SkyZoneData> mSkyZoneData;
    vector<DecalData> mDecalData;
    vector<DecalDraw> mDecalDraws;
    vector<DrawCall> mDraws;
    // The draws the view outlines, and where their objects are.
    vector<pair<u32, u32>> mOutlined;
    // As many as there may be; this frame's are the first ones.
    vector<ShadowPass> mShadowPasses;
    vector<ShadowViewData> mShadowViewData;
    // Each light's.
    vector<LightShadow> mLightShadows;
    // Draws so far.
    u64 mFrames = 0;
    // The views the item looked at is in.
    vector<u32> mCastsInto;
    vector<u32> mOrder;
    vector<Batch> mBatches;
    vec3 mBoundsMin{ 0.0f };
    vec3 mBoundsMax{ 0.0f };
    vector<LineVertex> mLineData;
};
}
