#include "bubble/render/gpu/renderer.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/gpu_binding.hpp"
#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/gpu/shaders.hpp"
#include "bubble/render/shadow_views.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "gpu_fog.hpp"
#include "gpu_fog_volume.hpp"
#include "gpu_grass.hpp"
#include "gpu_impostors.hpp"
#include "gpu_materials.hpp"
#include "gpu_occlusion.hpp"
#include "gpu_outline.hpp"
#include "gpu_particles.hpp"
#include "gpu_post.hpp"
#include "gpu_sky.hpp"
#include "gpu_water.hpp"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/packing.hpp>

namespace bubble
{
namespace
{
// wind.wgsl's.
struct WindData
{
    vec2 mWay{ 1.0f, 0.0f };
    vec2 mTravel{ 0.0f };
    f32 mStrength = 0;
    f32 mGusts = 0;
    f32 mGustSize = 1;
    f32 mTime = 0;
};
static_assert( sizeof( WindData ) == 32 );

WindData ToWindData( const opt<RenderWind>& windMaybe )
{
    if ( not windMaybe )
        return {};
    return WindData{ .mWay = windMaybe->mWay,
                     .mTravel = windMaybe->mTravel,
                     .mStrength = windMaybe->mStrength,
                     .mGusts = windMaybe->mGusts,
                     .mGustSize = windMaybe->mGustSize,
                     .mTime = windMaybe->mTime };
}
}

struct Renderer::FrameUniforms
{
    mat4 mViewProjection{ 1.0f };
    WindData mWind;
    vec3 mCameraPosition{ 0.0f };
    u32 mLightCount = 0;
    f32 mTime = 0;
    f32 mSkyLight = 1;
    u32 mSkyZoneCount = 0;
    u32 mOccluded = 0;
    u32 mLightWords = 0;
    f32 mLightSlices = 1;
    array<u32, 2> mPadding{};
    FogData mFog;
};
static_assert( sizeof( Renderer::FrameUniforms ) == 208 );
static_assert( offsetof( Renderer::FrameUniforms, mFog ) == 144 );
static_assert( offsetof( Renderer::FrameUniforms, mCameraPosition ) == 96 );
static_assert( offsetof( Renderer::FrameUniforms, mTime ) == 112 );

struct Renderer::LightData
{
    vec3 mPosition{ 0.0f };
    f32 mRange = 0;
    vec3 mDirection{ 0.0f };
    f32 mInnerCos = -1;
    vec3 mRadiance{ 0.0f };
    f32 mOuterCos = -1;
    u32 mDirectional = 0;
    // Its shadow views; none, no shadow.
    u32 mShadowFirst = 0;
    u32 mShadowCount = 0;
    f32 mFogShare = 1;
    // How much of its shadow is there.
    f32 mShadowShare = 1;
    array<u32, 3> mPadding{};
};
static_assert( sizeof( Renderer::LightData ) == 80 );
static_assert( offsetof( Renderer::LightData, mRadiance ) == 32 );

struct Renderer::ObjectData
{
    mat4 mModel{ 1.0f };
    mat4 mNormal{ 1.0f };
    vec4 mTint{ 1.0f };
    u32 mEntity = 0;
    // Where a skinned mesh's joint matrices start in the frame's skins.
    u32 mSkin = 0;
    // The decal it is drawn once more for.
    u32 mDecal = 0;
    // Its material's cut and how the wind moves it (GpuMaterial::mBends).
    u32 mBends = 0;
};
static_assert( sizeof( Renderer::ObjectData ) == 160 );
static_assert( offsetof( Renderer::ObjectData, mEntity ) == 144 );
static_assert( offsetof( Renderer::ObjectData, mSkin ) == 148 );
static_assert( offsetof( Renderer::ObjectData, mDecal ) == 152 );

struct Renderer::DecalData
{
    mat4 mToBox{ 1.0f };
    vec4 mTint{ 1.0f };
    vec3 mFrom{ 0.0f };
    f32 mTurnedCos = 0;
    vec3 mCustom{ 0.0f };
    f32 mPadding = 0;
};
static_assert( offsetof( Renderer::DecalData, mCustom ) == 96 );
static_assert( sizeof( Renderer::DecalData ) == 112 );

struct Renderer::SkyZoneData
{
    // Into the box's own space, in the world's meters.
    mat4 mToZone{ 1.0f };
    vec3 mHalf{ 0.0f };
    f32 mFade = 0;
    vec3 mColor{ 0.0f };
    f32 mLight = 0;
};
static_assert( sizeof( Renderer::SkyZoneData ) == 96 );

struct Renderer::ShadowViewData
{
    mat4 mViewProjection{ 1.0f };
    f32 mNormalOffset = 0;
    u32 mLayer = 0;
    array<u32, 2> mPadding{};
};
static_assert( sizeof( Renderer::ShadowViewData ) == 80 );

struct Renderer::LineVertex
{
    vec3 mPosition{ 0.0f };
    vec4 mColor{ 1.0f };
};
static_assert( sizeof( Renderer::LineVertex ) == 28 );

struct Renderer::UiVertex
{
    vec2 mPosition{ 0.0f };
    vec2 mUv{ 0.0f };
    vec4 mColor{ 1.0f };
    u32 mCanvas = 0;
    u32 mKind = 0;
    f32 mRange = 0;
    f32 mPadding = 0;
};
static_assert( sizeof( Renderer::UiVertex ) == 48 );

struct RenderView::PickState
{
    bool mDone = false;
    bool mMapped = false;
};

struct Renderer::Item
{
    const RenderItem& mSource;
    const GpuModel& mModel;
    ObjectData mObject;
    // Its box in the world, and the sphere around that box.
    vec3 mMin{ 0.0f };
    vec3 mMax{ 0.0f };
    vec3 mCentre{ 0.0f };
    f32 mRadius = 0;
    // How much its world matrix grows its model, at most.
    f32 mScale = 1;
    // One of many of an entity's: none has a level of its own remembered.
    bool mScattered = false;
    // What it is drawn as far off.
    OptRef<const GpuImpostor> mImpostorMaybe = {};
};

namespace
{
// Meters from the eye.
constexpr f32 cNearestImpostor = 25.0f;

// A print of bytes, told apart from others by its 64 bits; `print` is what
// came before them.
u64 Printed( u64 print, span<const byte> bytes )
{
    while ( not bytes.empty() )
    {
        u64 word = 0;
        const size_t count = min( bytes.size(), sizeof( word ) );
        std::memcpy( &word, bytes.data(), count );
        print = ( print ^ word ) * 0x9e3779b97f4a7c15ull;
        print ^= print >> 32;
        bytes = bytes.subspan( count );
    }
    return print;
}

template <typename T>
u64 PrintedOf( u64 print, const T& value )
{
    return Printed( print, AsBytes( value ) );
}
// A uniform's offset is a multiple of this on any GPU.
constexpr u64 cUniformStride = 256;
constexpr WGPUTextureFormat cPickFormat = WGPUTextureFormat_R32Uint;
// A copy's rows are this far apart at least: room for the one texel read.
constexpr u64 cPickBytes = 256;
// The picture as it was drawn, for a world that says nothing of it.
constexpr PostProcess cNoEffects{ .mBloom = 0.0f, .mAmbientOcclusion = 0.0f };

void OnPickMapped( WGPUMapAsyncStatus status, WGPUStringView, void* held, void* )
{
    const Scope<Ref<RenderView::PickState>> state( static_cast<Ref<RenderView::PickState>*>( held ) );
    ( *state )->mDone = true;
    ( *state )->mMapped = status == WGPUMapAsyncStatus_Success;
}

// The view and projection a camera sees through, depth reversed: the
// near plane at 1, the far one at 0 - glm's own projection with the two
// swapped.
mat4 Projection( const RenderCamera& camera, ivec2 size )
{
    const f32 aspect = static_cast<f32>( size.x ) / static_cast<f32>( size.y );
    return glm::perspectiveRH_ZO( camera.mFov, aspect, camera.mFar, camera.mNear );
}

mat4 ViewProjection( const RenderCamera& camera, ivec2 size )
{
    return Projection( camera, size ) * glm::inverse( camera.mWorld );
}

// The planes a view-projection's clip space is bounded by, each facing in:
// x and y from -w to w, depth from 0 to w.
struct Frustum
{
    array<vec4, 6> mPlanes;
};

Frustum FrustumOf( const mat4& viewProjection )
{
    const auto row = [&]( i32 at ) {
        return vec4( viewProjection[0][at], viewProjection[1][at], viewProjection[2][at], viewProjection[3][at] );
    };
    return Frustum{ .mPlanes = { row( 3 ) + row( 0 ), row( 3 ) - row( 0 ), row( 3 ) + row( 1 ), row( 3 ) - row( 1 ),
                                 row( 2 ), row( 3 ) - row( 2 ) } };
}

// Whether a box in the world may be seen: not wholly behind any plane.
bool Overlaps( const Frustum& frustum, vec3 min, vec3 max )
{
    for ( const vec4& plane : frustum.mPlanes )
    {
        // The box's corner farthest along the plane's normal.
        const vec3 corner( plane.x > 0 ? max.x : min.x, plane.y > 0 ? max.y : min.y, plane.z > 0 ? max.z : min.z );
        if ( glm::dot( vec3( plane ), corner ) + plane.w < 0.0f )
            return false;
    }
    return true;
}

// How a UI vertex lies: its position, uv, color, canvas, kind and range.
GpuVertexBufferLayout UiVertexLayout()
{
    const auto attribute = []( WGPUVertexFormat format, u64 offset, u32 location ) {
        WGPUVertexAttribute vertexAttribute = WGPU_VERTEX_ATTRIBUTE_INIT;
        vertexAttribute.format = format;
        vertexAttribute.offset = offset;
        vertexAttribute.shaderLocation = location;
        return vertexAttribute;
    };
    return GpuVertexBufferLayout{ .mStride = 48,
                                  .mAttributes =
                                      vector<WGPUVertexAttribute>{ attribute( WGPUVertexFormat_Float32x2, 0, 0 ),
                                                                   attribute( WGPUVertexFormat_Float32x2, 8, 1 ),
                                                                   attribute( WGPUVertexFormat_Float32x4, 16, 2 ),
                                                                   attribute( WGPUVertexFormat_Uint32, 32, 3 ),
                                                                   attribute( WGPUVertexFormat_Uint32, 36, 4 ),
                                                                   attribute( WGPUVertexFormat_Float32, 40, 5 ) } };
}

// The vertex buffers a model's mesh is drawn from: its vertices, and its
// skin beside them when it is skinned.
vector<GpuVertexBufferLayout> VertexLayouts( bool skinned )
{
    if ( skinned )
        return vector<GpuVertexBufferLayout>{ ModelVertexLayout(), ModelSkinLayout() };
    return vector<GpuVertexBufferLayout>{ ModelVertexLayout() };
}

// Where an item's model may reach in the world: its box's corners, moved.
void Grow( vec3& boundsMin, vec3& boundsMax, const mat4& world, vec3 min, vec3 max )
{
    for ( u32 corner = 0; corner < 8; ++corner )
    {
        const vec3 local( corner & 1 ? max.x : min.x, corner & 2 ? max.y : min.y, corner & 4 ? max.z : min.z );
        const vec3 point = vec3( world * vec4( local, 1.0f ) );
        boundsMin = glm::min( boundsMin, point );
        boundsMax = glm::max( boundsMax, point );
    }
}
}

Renderer::Renderer( Gpu& gpu, AssetRegistry& assets, RendererOptions options )
    : mGpu( gpu ),
      mAssets( gpu, assets ),
      mOptions( options )
{
    const auto withWind = []( string_view name ) {
        return format( "{}\n{}", EngineShader( name ), EngineShader( "wind.wgsl" ) );
    };
    mShadow = CreateShader( gpu, withWind( "shadow.wgsl" ), "shadow.wgsl" );
    mLines = CreateShader( gpu, EngineShader( "debug_lines.wgsl" ), "debug_lines.wgsl" );
    mPick = CreateShader( gpu, withWind( "pick.wgsl" ), "pick.wgsl" );
    mUi = CreateShader( gpu, EngineShader( "ui.wgsl" ), "ui.wgsl" );

    const WGPUShaderStage both = WGPUShaderStage_Vertex | WGPUShaderStage_Fragment;
    const auto shadowMap = []( u32 binding ) {
        WGPUBindGroupLayoutEntry entry = TextureEntry( binding, WGPUTextureSampleType_Depth );
        entry.texture.viewDimension = WGPUTextureViewDimension_2DArray;
        return entry;
    };
    vector<WGPUBindGroupLayoutEntry> frame{
        BufferEntry( 0, both, WGPUBufferBindingType_Uniform ),
        BufferEntry( 1, WGPUShaderStage_Fragment, WGPUBufferBindingType_ReadOnlyStorage ),
        shadowMap( 2 ),
        shadowMap( 6 ),
        shadowMap( 7 ),
        SamplerEntry( 3, WGPUSamplerBindingType_Comparison ),
        BufferEntry( 4, WGPUShaderStage_Fragment, WGPUBufferBindingType_ReadOnlyStorage ),
        BufferEntry( 5, WGPUShaderStage_Fragment, WGPUBufferBindingType_ReadOnlyStorage ),
        BufferEntry( 8, WGPUShaderStage_Fragment, WGPUBufferBindingType_ReadOnlyStorage ),
        VolumeEntry( 9 ),
        SamplerEntry( 10, WGPUSamplerBindingType_Filtering ),
        BufferEntry( 11, WGPUShaderStage_Fragment, WGPUBufferBindingType_ReadOnlyStorage ),
    };
    // The fog's light is worked out of the same (gpu_fog_volume).
    for ( WGPUBindGroupLayoutEntry& entry : frame )
        entry.visibility |= WGPUShaderStage_Compute;
    mFrameLayout = CreateLayout( gpu, "frame", frame );
    // The vertex stage reads an object's matrices and its skin's, the
    // fragment its tint.
    mObjectsLayout =
        CreateLayout( gpu, "objects",
                      vector<WGPUBindGroupLayoutEntry>{
                          BufferEntry( 0, both, WGPUBufferBindingType_ReadOnlyStorage ),
                          BufferEntry( 1, WGPUShaderStage_Vertex, WGPUBufferBindingType_ReadOnlyStorage ) } );
    // One of the views at a time.
    WGPUBindGroupLayoutEntry shadowView = BufferEntry( 0, both, WGPUBufferBindingType_Uniform );
    shadowView.buffer.hasDynamicOffset = true;
    mShadowFrameLayout = CreateLayout( gpu, "shadow frame", vector<WGPUBindGroupLayoutEntry>{ shadowView } );

    for ( const bool skinned : { false, true } )
        mShadowPipelines[skinned ? 1 : 0] = CreateRenderPipeline(
            gpu, GpuPipelineOptions{ .mLabel = "shadow",
                                     .mShader = mShadow.Get(),
                                     .mVertexEntry = skinned ? "vs_skinned" : "vs_main",
                                     .mFragmentEntry = "",
                                     .mBindGroupLayouts = { mShadowFrameLayout.Get(), mObjectsLayout.Get() },
                                     .mVertexBuffers = VertexLayouts( skinned ),
                                     .mColorFormat = WGPUTextureFormat_Undefined,
                                     .mDepth = cShadowDepth,
                                     .mTopology = WGPUPrimitiveTopology_TriangleList,
                                     // Both sides cast: a two-sided leaf as much
                                     // as a closed box, whose far side the
                                     // near one hides from the light anyway.
                                     .mCullMode = WGPUCullMode_None,
                                     .mBlend = false } );
    for ( const bool skinned : { false, true } )
        for ( const bool doubleSided : { false, true } )
            mDepthPipelines[( skinned ? 2 : 0 ) + ( doubleSided ? 1 : 0 )] = CreateRenderPipeline(
                gpu, GpuPipelineOptions{ .mLabel = "depth first",
                                         .mShader = mShadow.Get(),
                                         .mVertexEntry = skinned ? "vs_skinned" : "vs_main",
                                         .mFragmentEntry = "",
                                         .mBindGroupLayouts = { mShadowFrameLayout.Get(), mObjectsLayout.Get() },
                                         .mVertexBuffers = VertexLayouts( skinned ),
                                         .mColorFormat = WGPUTextureFormat_Undefined,
                                         .mDepth = GpuDepthOptions{ .mFormat = cDepthFormat },
                                         .mTopology = WGPUPrimitiveTopology_TriangleList,
                                         .mCullMode = doubleSided ? WGPUCullMode_None : WGPUCullMode_Back,
                                         .mBlend = false } );

    const auto lineAttribute = []( WGPUVertexFormat format, u64 offset, u32 location ) {
        WGPUVertexAttribute attribute = WGPU_VERTEX_ATTRIBUTE_INIT;
        attribute.format = format;
        attribute.offset = offset;
        attribute.shaderLocation = location;
        return attribute;
    };
    mLinePipeline = CreateRenderPipeline(
        gpu,
        GpuPipelineOptions{
            .mLabel = "debug lines",
            .mShader = mLines.Get(),
            .mVertexEntry = "vs_main",
            .mFragmentEntry = "fs_main",
            .mBindGroupLayouts = { mFrameLayout.Get() },
            .mVertexBuffers = { GpuVertexBufferLayout{
                .mStride = sizeof( LineVertex ),
                .mAttributes = { lineAttribute( WGPUVertexFormat_Float32x3, offsetof( LineVertex, mPosition ), 0 ),
                                 lineAttribute( WGPUVertexFormat_Float32x4, offsetof( LineVertex, mColor ), 1 ) } } },
            .mColorFormat = cHdrFormat,
            .mDepth = GpuDepthOptions{ .mFormat = cDepthFormat,
                                       .mCompare = WGPUCompareFunction_Greater,
                                       .mWrite = false,
                                       .mBias = 0,
                                       .mBiasSlopeScale = 0 },
            .mTopology = WGPUPrimitiveTopology_LineList,
            .mCullMode = WGPUCullMode_None,
            .mBlend = true,
            .mSamples = mOptions.mSamples } );
    for ( const bool skinned : { false, true } )
        for ( const bool doubleSided : { false, true } )
            mPickPipelines[( skinned ? 2 : 0 ) + ( doubleSided ? 1 : 0 )] = CreateRenderPipeline(
                gpu, GpuPipelineOptions{ .mLabel = "pick",
                                         .mShader = mPick.Get(),
                                         .mVertexEntry = skinned ? "vs_skinned" : "vs_main",
                                         .mFragmentEntry = "fs_main",
                                         .mBindGroupLayouts = { mFrameLayout.Get(), mObjectsLayout.Get() },
                                         .mVertexBuffers = VertexLayouts( skinned ),
                                         .mColorFormat = cPickFormat,
                                         .mDepth = GpuDepthOptions{ .mFormat = cDepthFormat },
                                         .mTopology = WGPUPrimitiveTopology_TriangleList,
                                         .mCullMode = doubleSided ? WGPUCullMode_None : WGPUCullMode_Back,
                                         .mBlend = false } );

    // The UI: its canvases' matrices, then each batch's texture.
    mUiCanvasLayout = CreateLayout( gpu, "ui canvases",
                                    vector<WGPUBindGroupLayoutEntry>{ BufferEntry(
                                        0, WGPUShaderStage_Vertex, WGPUBufferBindingType_ReadOnlyStorage ) } );
    mUiImageLayout =
        CreateLayout( gpu, "ui image",
                      vector<WGPUBindGroupLayoutEntry>{ TextureEntry( 0, WGPUTextureSampleType_Float ),
                                                        SamplerEntry( 1, WGPUSamplerBindingType_Filtering ) } );
    // In the world among the surfaces: behind what is nearer, hiding nothing.
    mUiWorldPipeline = CreateRenderPipeline(
        gpu, GpuPipelineOptions{ .mLabel = "ui in the world",
                                 .mShader = mUi.Get(),
                                 .mVertexEntry = "vs_main",
                                 .mFragmentEntry = "fs_main",
                                 .mBindGroupLayouts = { mUiCanvasLayout.Get(), mUiImageLayout.Get() },
                                 .mVertexBuffers = { UiVertexLayout() },
                                 .mColorFormat = cHdrFormat,
                                 .mDepth = GpuDepthOptions{ .mFormat = cDepthFormat,
                                                            .mCompare = WGPUCompareFunction_Greater,
                                                            .mWrite = false,
                                                            .mBias = 0,
                                                            .mBiasSlopeScale = 0 },
                                 .mTopology = WGPUPrimitiveTopology_TriangleList,
                                 .mCullMode = WGPUCullMode_None,
                                 .mBlend = true,
                                 .mSamples = mOptions.mSamples } );
    WGPUSamplerDescriptor uiSampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
    uiSampler.label = ToGpuString( "ui" );
    uiSampler.magFilter = WGPUFilterMode_Linear;
    uiSampler.minFilter = WGPUFilterMode_Linear;
    uiSampler.mipmapFilter = WGPUMipmapFilterMode_Linear;
    mUiSampler = GpuSamplerHandle( wgpuDeviceCreateSampler( gpu.Device(), &uiSampler ) );
    mUiWhite = GpuTexture( gpu, GpuTextureOptions{ .mSize = ivec2( 1 ), .mMips = 1, .mLabel = "ui white" } );
    const array<u8, 4> white{ 255, 255, 255, 255 };
    mUiWhite.Write( gpu, 0, AsBytes( white ) );
    Fit( mUiCanvases, sizeof( mat4 ), "ui canvases" );
    Fit( mUiVertices, sizeof( UiVertex ), "ui vertices", WGPUBufferUsage_Vertex );

    WGPUSamplerDescriptor sampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sampler.label = ToGpuString( "shadow" );
    sampler.magFilter = WGPUFilterMode_Linear;
    sampler.minFilter = WGPUFilterMode_Linear;
    sampler.compare = WGPUCompareFunction_GreaterEqual;
    mShadowSampler = GpuSamplerHandle( wgpuDeviceCreateSampler( gpu.Device(), &sampler ) );
    MakeShadowMaps();
    mFrame = GpuBuffer( gpu, WGPUBufferUsage_Uniform, sizeof( FrameUniforms ), "frame" );
    mImpostorFrame = GpuBuffer( gpu, WGPUBufferUsage_Uniform, sizeof( FrameUniforms ), "impostor frame" );
    // Room for one of each: a storage binding is never empty.
    Fit( mLights, sizeof( LightData ), "lights" );
    Fit( mLightBits, sizeof( u32 ), "light grid" );
    Fit( mObjects, sizeof( ObjectData ), "objects" );
    Fit( mSkins, sizeof( mat4 ), "skins" );
    Fit( mSkyZones, sizeof( SkyZoneData ), "sky zones" );
    Fit( mDecals, sizeof( DecalData ), "decals" );
    mFogVolume = CreateScope<GpuFogVolume>( gpu, mFrameLayout.Get(), mObjectsLayout.Get() );
    MakeBindGroups();
    mSky = CreateScope<GpuSky>( gpu, mOptions.mSamples );
    mPost = CreateScope<GpuPost>( gpu );
    mOcclusion = CreateScope<GpuOcclusion>( gpu );
    mParticles = CreateScope<GpuParticles>( gpu, mFrameLayout.Get(), mObjectsLayout.Get(), mSky->LightLayout(),
                                            mOptions.mSamples );
    mGrass =
        CreateScope<GpuGrass>( gpu, mFrameLayout.Get(), mObjectsLayout.Get(), mSky->LightLayout(), mOptions.mSamples );
    mWater =
        CreateScope<GpuWater>( gpu, mFrameLayout.Get(), mObjectsLayout.Get(), mSky->LightLayout(), mOptions.mSamples );
    mOutline = CreateScope<GpuOutline>( gpu, mPick.Get(), mFrameLayout.Get(), mObjectsLayout.Get(), mOptions.mSamples );
    mMaterials = CreateScope<GpuMaterials>( gpu, assets, mAssets, mFrameLayout.Get(), mObjectsLayout.Get(),
                                            mSky->LightLayout(), mShadowFrameLayout.Get(), mOptions.mSamples );
    mImpostors = CreateScope<GpuImpostors>( gpu, *mMaterials, mFrameLayout.Get(), mObjectsLayout.Get(),
                                            mSky->LightLayout(), mShadowFrameLayout.Get(), mOptions.mSamples );
}

Renderer::~Renderer() = default;

void Renderer::MakeShadowMaps()
{
    const auto set = [&]( ShadowKind kind, u32 size, u32 most, string_view label ) {
        ShadowMap& map = mShadowMaps[static_cast<size_t>( kind )];
        map = {};
        map.mSize = size;
        map.mMost = most;
        map.mLabel = label;
        FitLayers( map, 0 );
    };
    set( ShadowKind::Sun, mOptions.mShadowMapSize, mOptions.mShadowCascades, "sun shadows" );
    set( ShadowKind::Spot, mOptions.mSpotShadowMapSize, mOptions.mSpotShadows, "spot shadows" );
    set( ShadowKind::Point, mOptions.mPointShadowMapSize, mOptions.mPointShadows * 6, "point shadows" );
    const u32 most = max( mOptions.mShadowCascades + mOptions.mSpotShadows + mOptions.mPointShadows * 6, 1u );
    mShadowPasses.resize( most );
    mShadowFrame = GpuBuffer( mGpu, WGPUBufferUsage_Uniform, ( most + 1 ) * cUniformStride, "shadow frame" );
    Fit( mShadowViews, most * sizeof( ShadowViewData ), "shadow views" );
}

void Renderer::SetOptions( const RendererOptions& options )
{
    if ( options.mSamples != mOptions.mSamples )
        throw logic_error( format( "Renderer::SetOptions: it draws {} samples a pixel, not {}: make another",
                                   mOptions.mSamples, options.mSamples ) );
    mOptions = options;
    MakeShadowMaps();
    MakeBindGroups();
}

bool Renderer::Fit( GpuBuffer& buffer, u64 bytes, string_view label, WGPUBufferUsage usage )
{
    if ( buffer and buffer.Size() >= bytes )
        return false;
    // Twice as much as asked: a scene that grows a little does not make it
    // again every frame.
    buffer = GpuBuffer( mGpu, usage, max( bytes * 2, buffer.Size() * 2 ), label );
    return true;
}

RenderView::RenderView() = default;
RenderView::~RenderView() = default;

void RenderView::Pick( ivec2 pixel )
{
    mPickWanted = pixel;
}

opt<Entity> RenderView::TryPicked()
{
    if ( not mPicking or not mPicking->mDone )
        return nullopt;
    Entity picked;
    if ( mPicking->mMapped )
    {
        array<byte, 4> texel{};
        const auto* mapped = static_cast<const byte*>(
            wgpuBufferGetConstMappedRange( mPickBuffer.Get(), 0, static_cast<size_t>( cPickBytes ) ) );
        if ( mapped != nullptr )
            copy_n( mapped, texel.size(), texel.data() );
        wgpuBufferUnmap( mPickBuffer.Get() );
        picked = Entity( bit_cast<u32>( texel ) );
    }
    mPicking.reset();
    return picked;
}

void Renderer::EncodeOutline( RenderView& view, WGPUCommandEncoder encoder, ivec2 size )
{
    const GpuRenderPassHandle pass = mOutline->BeginMask( encoder, view.mOutline, size );
    wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, mFrameGroup.Get(), 0, nullptr );
    wgpuRenderPassEncoderSetBindGroup( pass.Get(), 1, mObjectsGroup.Get(), 0, nullptr );
    for ( const auto& [at, object] : mOutlined )
    {
        const DrawCall& draw = mDraws[at];
        wgpuRenderPassEncoderSetPipeline( pass.Get(), mOutline->MaskPipeline( draw.mSkinned ) );
        draw.mModel.Bind( pass.Get() );
        draw.mModel.Draw( pass.Get(), draw.mMesh, draw.mLod, object, 1 );
    }
    wgpuRenderPassEncoderEnd( pass.Get() );
}

void Renderer::EncodePick( RenderView& view, WGPUCommandEncoder encoder, ivec2 size )
{
    const ivec2 pixel = glm::clamp( *view.mPickWanted, ivec2( 0 ), size - 1 );
    view.mPickWanted.reset();
    if ( not view.mPickIds or view.mPickIds.Size() != size )
    {
        view.mPickIds =
            GpuTexture( mGpu, GpuTextureOptions{ .mSize = size,
                                                 .mMips = 1,
                                                 .mFormat = cPickFormat,
                                                 .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc,
                                                 .mLabel = "pick" } );
        view.mPickDepth = GpuTexture( mGpu, GpuTextureOptions{ .mSize = size,
                                                               .mMips = 1,
                                                               .mFormat = cDepthFormat,
                                                               .mUsage = WGPUTextureUsage_RenderAttachment,
                                                               .mLabel = "pick depth" } );
    }
    {
        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        color.view = view.mPickIds.View();
        color.loadOp = WGPULoadOp_Clear;
        color.storeOp = WGPUStoreOp_Store;
        // Entity::Null where nothing is drawn.
        color.clearValue = WGPUColor{ static_cast<f64>( ~0u ), 0.0, 0.0, 0.0 };
        WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
        depth.view = view.mPickDepth.View();
        depth.depthLoadOp = WGPULoadOp_Clear;
        depth.depthStoreOp = WGPUStoreOp_Discard;
        depth.depthClearValue = 0.0f;
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.label = ToGpuString( "pick" );
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &color;
        descriptor.depthStencilAttachment = &depth;
        descriptor.timestampWrites = mGpu.TimePass( "pick" );
        const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder, &descriptor ) );
        // The one pixel asked for is all that is shaded.
        wgpuRenderPassEncoderSetScissorRect( pass.Get(), static_cast<u32>( pixel.x ), static_cast<u32>( pixel.y ), 1,
                                             1 );
        wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, mFrameGroup.Get(), 0, nullptr );
        wgpuRenderPassEncoderSetBindGroup( pass.Get(), 1, mObjectsGroup.Get(), 0, nullptr );
        OptRef<const GpuModel> boundModel;
        for ( const Batch& batch : mBatches )
        {
            const DrawCall& draw = mDraws[mOrder[batch.mDraw]];
            wgpuRenderPassEncoderSetPipeline(
                pass.Get(), mPickPipelines[( draw.mSkinned ? 2 : 0 ) + ( draw.mMaterial.mDoubleSided ? 1 : 0 )].Get() );
            if ( boundModel != OptRef<const GpuModel>( draw.mModel ) )
            {
                draw.mModel.Bind( pass.Get() );
                boundModel = draw.mModel;
            }
            draw.mModel.Draw( pass.Get(), draw.mMesh, draw.mLod, batch.mFirstInstance, batch.mInstances );
        }
        wgpuRenderPassEncoderEnd( pass.Get() );
    }
    // A new buffer for each pick: one still mapping for the last one goes
    // its own way.
    view.mPickBuffer = GpuBuffer( mGpu, WGPUBufferUsage_MapRead, cPickBytes, "pick" );
    WGPUTexelCopyTextureInfo source = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
    source.texture = view.mPickIds.Get();
    source.origin = WGPUOrigin3D{ static_cast<u32>( pixel.x ), static_cast<u32>( pixel.y ), 0 };
    WGPUTexelCopyBufferInfo destination = WGPU_TEXEL_COPY_BUFFER_INFO_INIT;
    destination.buffer = view.mPickBuffer.Get();
    destination.layout.bytesPerRow = static_cast<u32>( cPickBytes );
    destination.layout.rowsPerImage = 1;
    const WGPUExtent3D extent{ 1, 1, 1 };
    wgpuCommandEncoderCopyTextureToBuffer( encoder, &source, &destination, &extent );
}

void Renderer::MakeBindGroups()
{
    vector<WGPUBindGroupEntry> frame{ BufferBinding( 0, mFrame ),
                                      BufferBinding( 1, mLights ),
                                      TextureBinding( 2, mShadowMaps[0].mTexture.View() ),
                                      SamplerBinding( 3, mShadowSampler.Get() ),
                                      BufferBinding( 4, mSkyZones ),
                                      BufferBinding( 5, mShadowViews ),
                                      TextureBinding( 6, mShadowMaps[1].mTexture.View() ),
                                      TextureBinding( 7, mShadowMaps[2].mTexture.View() ),
                                      BufferBinding( 8, mDecals ),
                                      BufferBinding( 11, mLightBits ),
                                      SamplerBinding( 10, mFogVolume->Sampler() ),
                                      TextureBinding( 9, mFogVolume->View() ) };
    mFrameGroup = CreateGroup( mGpu, "frame", mFrameLayout.Get(), frame );
    frame.back() = TextureBinding( 9, mFogVolume->None() );
    mFogFrameGroup = CreateGroup( mGpu, "frame of the fog", mFrameLayout.Get(), frame );
    frame.front() = BufferBinding( 0, mImpostorFrame );
    mImpostorFrameGroup = CreateGroup( mGpu, "frame of an impostor", mFrameLayout.Get(), frame );
    WGPUBindGroupEntry shadowView = BufferBinding( 0, mShadowFrame );
    shadowView.size = sizeof( FrameUniforms );
    mShadowFrameGroup =
        CreateGroup( mGpu, "shadow frame", mShadowFrameLayout.Get(), vector<WGPUBindGroupEntry>{ shadowView } );
    mObjectsGroup =
        CreateGroup( mGpu, "objects", mObjectsLayout.Get(),
                     vector<WGPUBindGroupEntry>{ BufferBinding( 0, mObjects ), BufferBinding( 1, mSkins ) } );
    mUiCanvasGroup = CreateGroup( mGpu, "ui canvases", mUiCanvasLayout.Get(),
                                  vector<WGPUBindGroupEntry>{ BufferBinding( 0, mUiCanvases ) } );
}

bool Renderer::FitLayers( ShadowMap& map, u32 layers )
{
    const u32 had = static_cast<u32>( map.mLayers.size() );
    if ( map.mTexture and layers <= had )
        return false;
    // Twice as many: who walks past lamps does not have them made again at
    // every one.
    layers = layers == 0 ? 0 : max( layers, min( had * 2, map.mMost ) );
    // Until there is something to draw, a texel to bind. Two at least: a view
    // of one layer would be no array to the shader.
    const i32 size = layers == 0 ? 1 : static_cast<i32>( map.mSize );
    map.mTexture = GpuTexture(
        mGpu, GpuTextureOptions{ .mSize = ivec2( size ),
                                 .mMips = 1,
                                 .mFormat = cDepthFormat,
                                 .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                 .mLayers = max( layers, 2u ),
                                 .mLabel = map.mLabel } );
    map.mLayers.clear();
    for ( u32 layer = 0; layer < layers; ++layer )
        map.mLayers.push_back( ShadowLayer{ .mView = map.mTexture.MakeLayerView( layer ) } );
    return true;
}

void Renderer::AddShadow( const ShadowView& shadow, ShadowKind kind, const RenderScene& scene, u32 light )
{
    const RenderLight& from = scene.mLights[light];
    ShadowPass& pass = mShadowPasses[mShadowViewData.size()];
    pass.mViewProjection = shadow.mViewProjection;
    pass.mKind = kind;
    pass.mLight = light;
    pass.mExcept = kind == ShadowKind::Sun ? Entity::Null : from.mEntity;
    pass.mFrom = kind == ShadowKind::Sun ? vec4( -from.mDirection, 0.0f ) : vec4( from.mPosition, 1.0f );
    pass.mPrint = PrintedOf( 1, shadow.mViewProjection );
    pass.mKept = false;
    pass.mDraws.clear();
    mShadowViewData.push_back( ShadowViewData{ .mViewProjection = shadow.mViewProjection,
                                               .mNormalOffset = shadow.mTexel * 1.5f,
                                               .mLayer = 0,
                                               .mPadding = {} } );
}

void Renderer::Cast( ShadowPass& shadow, const DrawCall& draw, u64 print )
{
    shadow.mDraws.push_back( draw );
    shadow.mPrint = PrintedOf( shadow.mPrint, print );
}

u64 Renderer::PrintOf( const DrawCall& draw, span<const byte> wind, f32 time ) const
{
    const Item& item = mItems[draw.mItem];
    const ObjectData object = ObjectOf( draw );
    const AssetEntryBase& model = item.mSource.mModel.Entry();
    u64 print = PrintedOf( 1, model.Id() );
    print = PrintedOf( print, array<u32, 4>{ model.Version(), draw.mMesh, draw.mLod, object.mBends } );
    print = PrintedOf( print, object.mModel );
    // Its picture is chosen by it; for the rest it is where the skin is, and
    // that may be another place with the same in it.
    if ( draw.mImpostor != ~0u )
        print = PrintedOf( print, object.mSkin );
    else if ( draw.mSkinned )
        print = Printed(
            print, AsBytes( mSkinData )
                       .subspan( object.mSkin * sizeof( mat4 ), item.mModel.RestSkin().size() * sizeof( mat4 ) ) );
    // What of it is cut out is its material's and its tint's; any other color
    // casts the same.
    if ( draw.mMaterial.mCutout )
        print = PrintedOf( PrintedOf( print, draw.mMaterial.mGeneration ), object.mTint );
    if ( draw.mMaterial.mTimed )
        print = PrintedOf( print, time );
    // Its sway and flutter.
    if ( ( object.mBends & 0x00ffff00u ) != 0 )
        print = Printed( print, wind );
    return print;
}

bool Renderer::PlaceShadows( span<ShadowPass> shadows )
{
    array<u32, 3> wanted{};
    for ( const ShadowPass& shadow : shadows )
        ++wanted[static_cast<size_t>( shadow.mKind )];
    bool grown = false;
    for ( size_t kind = 0; kind < wanted.size(); ++kind )
        grown = FitLayers( mShadowMaps[kind], wanted[kind] ) or grown;

    const auto take = [&]( size_t at, ShadowLayer& layer ) {
        ShadowPass& shadow = shadows[at];
        shadow.mLayer = static_cast<u32>( &layer - mShadowMaps[static_cast<size_t>( shadow.mKind )].mLayers.data() );
        shadow.mKept = layer.mPrint == shadow.mPrint;
        layer.mPrint = shadow.mPrint;
        layer.mUsed = mFrames;
        mShadowViewData[at].mLayer = shadow.mLayer;
    };
    // First those that are there, so none of them is drawn over; the others
    // where nobody looked for longest.
    for ( const bool there : { true, false } )
        for ( size_t at = 0; at < shadows.size(); ++at )
        {
            vector<ShadowLayer>& layers = mShadowMaps[static_cast<size_t>( shadows[at].mKind )].mLayers;
            if ( there )
            {
                const auto found = ranges::find_if( layers, [&]( const ShadowLayer& layer ) {
                    return layer.mPrint == shadows[at].mPrint and layer.mUsed != mFrames;
                } );
                if ( found != layers.end() )
                    take( at, *found );
            }
            else if ( not shadows[at].mKept )
                take( at, *ranges::min_element( layers, {}, &ShadowLayer::mUsed ) );
        }
    return grown;
}

void Renderer::ChooseShadows( const RenderScene& scene, const RenderCamera& camera, f32 aspect, const mat4& seen )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Render: shadow views" );
    mShadowViewData.clear();
    mLightShadows.assign( scene.mLights.size(), LightShadow() );
    if ( mItems.empty() )
        return;
    const auto views = [&] { return static_cast<u32>( mShadowViewData.size() ); };

    // The sun: the first directional light that casts shadows.
    const auto sun = ranges::find_if( scene.mLights, []( const RenderLight& light ) {
        return light.mKind == RenderLightKind::Directional and light.mShadows;
    } );
    if ( sun != scene.mLights.end() and mOptions.mShadowCascades > 0 )
    {
        const u32 sunAt = static_cast<u32>( sun - scene.mLights.begin() );
        for ( const ShadowView& cascade : CascadesOf( sun->mDirection, camera, aspect, sun->mShadowDistance, mBoundsMin,
                                                      mBoundsMax, mOptions.mShadowCascades, mOptions.mShadowMapSize ) )
            AddShadow( cascade, ShadowKind::Sun, scene, sunAt );
        mLightShadows[sunAt] = LightShadow{ .mFirst = 0, .mCount = views() };
    }

    // The lamps nearest for their reach, wherever the eye looks; of them those
    // whose light may be seen. What is nearly too far has only some of its
    // shadow, none where the first left out is: walking by, one goes over
    // into the other.
    const vec3 eye( camera.mWorld[3] );
    const Frustum frustum = FrustumOf( seen );
    const auto forNearest = [&]( RenderLightKind kind, u32 most, const auto& add ) {
        vector<pair<f32, u32>> lamps;
        for ( u32 at = 0; at < scene.mLights.size(); ++at )
        {
            const RenderLight& light = scene.mLights[at];
            if ( light.mKind == kind and light.mShadows and light.mRange > 0.0f )
                lamps.emplace_back( glm::length( light.mPosition - eye ) / light.mRange, at );
        }
        ranges::sort( lamps );
        const bool all = lamps.size() <= most;
        const f32 end = all ? 0.0f : lamps[most].first;
        lamps.resize( min( lamps.size(), size_t{ most } ) );
        for ( const auto& [distance, at] : lamps )
        {
            const RenderLight& light = scene.mLights[at];
            const f32 share = all ? 1.0f : min( ( end - distance ) / max( end * 0.25f, 1e-4f ), 1.0f );
            const auto [low, high] = LampBounds( light );
            if ( share <= 0.0f or not Overlaps( frustum, low, high ) )
                continue;
            const u32 first = views();
            add( light, at );
            mLightShadows[at] = LightShadow{ .mFirst = first, .mCount = views() - first, .mShare = share };
        }
    };
    forNearest( RenderLightKind::Spot, mOptions.mSpotShadows, [&]( const RenderLight& light, u32 at ) {
        AddShadow( SpotShadowView( light, mOptions.mSpotShadowMapSize ), ShadowKind::Spot, scene, at );
    } );
    forNearest( RenderLightKind::Point, mOptions.mPointShadows, [&]( const RenderLight& light, u32 at ) {
        for ( const ShadowView& face : PointShadowViews( light, mOptions.mPointShadowMapSize ) )
            AddShadow( face, ShadowKind::Point, scene, at );
    } );
}

void Renderer::Resize( RenderView& view, ivec2 size )
{
    if ( view.mHdr and view.mHdr.Size() == size )
        return;
    view.mHdr = GpuTexture(
        mGpu, GpuTextureOptions{ .mSize = size,
                                 .mMips = 1,
                                 .mFormat = cHdrFormat,
                                 .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                 .mLabel = "hdr" } );
    view.mDepth = GpuTexture(
        mGpu, GpuTextureOptions{ .mSize = size,
                                 .mMips = 1,
                                 .mFormat = cDepthFormat,
                                 // The water looks at it.
                                 .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                 .mSamples = mOptions.mSamples,
                                 .mLabel = "depth" } );
    if ( mOptions.mSamples > 1 )
        view.mSamples = GpuTexture(
            mGpu, GpuTextureOptions{ .mSize = size,
                                     .mMips = 1,
                                     .mFormat = cHdrFormat,
                                     .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                     .mSamples = mOptions.mSamples,
                                     .mLabel = "samples" } );
    view.mPost = {};
}

WGPURenderPipeline Renderer::UiScreenFor( WGPUTextureFormat format )
{
    GpuRenderPipelineHandle& pipeline = mUiScreenPipelines[static_cast<u32>( format )];
    if ( not pipeline )
        pipeline = CreateRenderPipeline(
            mGpu, GpuPipelineOptions{ .mLabel = "ui on the screen",
                                      .mShader = mUi.Get(),
                                      .mVertexEntry = "vs_main",
                                      .mFragmentEntry = "fs_main",
                                      .mBindGroupLayouts = { mUiCanvasLayout.Get(), mUiImageLayout.Get() },
                                      .mVertexBuffers = { UiVertexLayout() },
                                      .mColorFormat = format,
                                      .mDepth = nullopt,
                                      .mTopology = WGPUPrimitiveTopology_TriangleList,
                                      .mCullMode = WGPUCullMode_None,
                                      .mBlend = true } );
    return pipeline.Get();
}

void Renderer::PrepareUi( const UiScene& ui, const mat4& viewProjection, ivec2 size )
{
    mUiVertexData.clear();
    mUiCanvasData.clear();
    mUiBatches.clear();
    mUiImageGroups.clear();
    for ( const UiCanvasView& canvas : ui.mCanvases )
    {
        if ( canvas.mWorld )
        {
            mUiCanvasData.push_back( viewProjection * canvas.mToWorld );
            continue;
        }
        // Its pixels across the target, Y down.
        mat4 toClip( 1.0f );
        toClip[0][0] = 2.0f / max( canvas.mSize.x, 1.0f );
        toClip[1][1] = -2.0f / max( canvas.mSize.y, 1.0f );
        toClip[3][0] = -1.0f;
        toClip[3][1] = 1.0f;
        mUiCanvasData.push_back( toClip );
    }
    (void)size;
    for ( const UiQuad& quad : ui.mQuads )
    {
        if ( quad.mCanvas >= ui.mCanvases.size() )
            continue;
        WGPUTextureView texture = mUiWhite.View();
        f32 range = 0;
        if ( quad.mKind == UiQuadKind::Glyph )
        {
            const auto atlasMaybe = mAssets.TryFont( quad.mFont );
            if ( not atlasMaybe )
                continue;
            texture = atlasMaybe->View();
            range = quad.mFont.TryGet()->mRange;
        }
        else if ( quad.mImage )
        {
            const auto imageMaybe = mAssets.TryTexture( quad.mImage );
            if ( not imageMaybe )
                continue;
            texture = imageMaybe->View();
        }
        const bool world = ui.mCanvases[quad.mCanvas].mWorld;
        if ( mUiBatches.empty() or mUiBatches.back().mTexture != texture or mUiBatches.back().mWorld != world )
            mUiBatches.push_back( UiBatch{ .mFirst = static_cast<u32>( mUiVertexData.size() ),
                                           .mCount = 0,
                                           .mTexture = texture,
                                           .mWorld = world } );
        if ( not mUiImageGroups.contains( texture ) )
            mUiImageGroups.emplace(
                texture, CreateGroup( mGpu, "ui image", mUiImageLayout.Get(),
                                      vector<WGPUBindGroupEntry>{ TextureBinding( 0, texture ),
                                                                  SamplerBinding( 1, mUiSampler.Get() ) } ) );
        const auto corner = [&]( f32 x, f32 y ) {
            return UiVertex{ .mPosition = vec2( x ? quad.mMax.x : quad.mMin.x, y ? quad.mMax.y : quad.mMin.y ),
                             .mUv = vec2( x ? quad.mUvMax.x : quad.mUvMin.x, y ? quad.mUvMax.y : quad.mUvMin.y ),
                             .mColor = quad.mColor,
                             .mCanvas = quad.mCanvas,
                             .mKind = quad.mKind == UiQuadKind::Glyph ? 1u : 0u,
                             .mRange = range,
                             .mPadding = 0 };
        };
        for ( const auto& [x, y] : { pair<f32, f32>( 0, 0 ), pair<f32, f32>( 1, 0 ), pair<f32, f32>( 1, 1 ),
                                     pair<f32, f32>( 0, 0 ), pair<f32, f32>( 1, 1 ), pair<f32, f32>( 0, 1 ) } )
            mUiVertexData.push_back( corner( x, y ) );
        mUiBatches.back().mCount += 6;
    }
}

void Renderer::DrawUi( WGPURenderPassEncoder pass, bool world, WGPURenderPipeline pipeline )
{
    bool bound = false;
    for ( const UiBatch& batch : mUiBatches )
    {
        if ( batch.mWorld != world )
            continue;
        if ( not bound )
        {
            wgpuRenderPassEncoderSetPipeline( pass, pipeline );
            wgpuRenderPassEncoderSetBindGroup( pass, 0, mUiCanvasGroup.Get(), 0, nullptr );
            wgpuRenderPassEncoderSetVertexBuffer( pass, 0, mUiVertices.Get(), 0, WGPU_WHOLE_SIZE );
            bound = true;
        }
        wgpuRenderPassEncoderSetBindGroup( pass, 1, mUiImageGroups.at( batch.mTexture ).Get(), 0, nullptr );
        wgpuRenderPassEncoderDraw( pass, batch.mCount, 1, batch.mFirst, 0 );
    }
}

void Renderer::Collect( const RenderScene& scene, vec3 eye )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Render: collect" );
    mItems.clear();
    mSkinData.clear();
    mBoundsMin = vec3( numeric_limits<f32>::max() );
    mBoundsMax = vec3( -numeric_limits<f32>::max() );
    for ( const RenderItem& source : scene.mItems )
    {
        const auto modelMaybe = mAssets.TryModel( source.mModel );
        if ( not modelMaybe )
            continue;
        const mat3 turn( source.mWorld );
        Item item{ .mSource = source,
                   .mModel = *modelMaybe,
                   .mObject = ObjectData{ .mModel = source.mWorld,
                                          .mNormal = mat4( glm::transpose( glm::inverse( turn ) ) ),
                                          .mTint = source.mTint,
                                          .mEntity = static_cast<u32>( source.mEntity ),
                                          .mSkin = 0,
                                          .mDecal = 0,
                                          .mBends = 0 },
                   .mMin = vec3( numeric_limits<f32>::max() ),
                   .mMax = vec3( -numeric_limits<f32>::max() ),
                   .mCentre = vec3( 0.0f ),
                   .mRadius = 0,
                   .mScale = max( { glm::length( turn[0] ), glm::length( turn[1] ), glm::length( turn[2] ) } ) };
        // Its skin as posed, or at rest when the pose is not for this model.
        const vector<mat4>& rest = modelMaybe->RestSkin();
        if ( not rest.empty() )
        {
            item.mObject.mSkin = static_cast<u32>( mSkinData.size() );
            if ( source.mSkinCount == rest.size() )
                mSkinData.insert( mSkinData.end(), scene.mSkins.begin() + source.mSkinFirst,
                                  scene.mSkins.begin() + source.mSkinFirst + source.mSkinCount );
            else
                mSkinData.insert( mSkinData.end(), rest.begin(), rest.end() );
        }
        Grow( item.mMin, item.mMax, source.mWorld, modelMaybe->Min(), modelMaybe->Max() );
        item.mCentre = ( item.mMin + item.mMax ) * 0.5f;
        item.mRadius = glm::length( item.mMax - item.mMin ) * 0.5f;
        mBoundsMin = glm::min( mBoundsMin, item.mMin );
        mBoundsMax = glm::max( mBoundsMax, item.mMax );
        mItems.push_back( std::move( item ) );
    }
    CollectScatters( scene, eye );
}

void Renderer::CollectScatters( const RenderScene& scene, vec3 eye )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Scatters" );
    mScattered.clear();
    size_t kinds = 0;
    for ( const RenderScatter& scatter : scene.mScatters )
        kinds += scatter.mLayout->mModels.size();
    // The items keep links into it.
    mScattered.reserve( kinds );
    vector<OptRef<const GpuModel>> models;
    vector<OptRef<const GpuImpostor>> impostors;
    const auto frameFor = [&]( const mat4& viewProjection, vec3 from ) {
        FrameUniforms frame;
        frame.mViewProjection = viewProjection;
        frame.mCameraPosition = from;
        mImpostorFrame.Write( mGpu, 0, AsBytes( frame ) );
        return mImpostorFrameGroup.Get();
    };
    for ( const RenderScatter& scatter : scene.mScatters )
    {
        const ScatterLayout& layout = *scatter.mLayout;
        const size_t first = mScattered.size();
        models.clear();
        impostors.clear();
        for ( size_t kind = 0; kind < layout.mModels.size(); ++kind )
        {
            models.push_back( mAssets.TryModel( layout.mModels[kind] ) );
            mScattered.push_back( RenderItem{ .mEntity = scatter.mEntity,
                                              .mModel = layout.mModels[kind],
                                              .mMaterials = layout.mMaterials[kind],
                                              .mCastsShadows = scatter.mCastsShadows,
                                              .mTakesDecals = false } );
            const bool pictured = scatter.mImpostors and mOptions.mImpostorPixels > 0.0f and models.back();
            impostors.push_back(
                pictured ? mImpostors->TryFor( layout.mModels[kind], *models.back(), layout.mMaterials[kind], frameFor )
                         : nullopt );
        }
        for ( const ScatterCell& cell : layout.mCells )
        {
            if ( glm::distance( eye, glm::clamp( eye, cell.mMin, cell.mMax ) ) >= scatter.mDistance )
                continue;
            for ( const ScatterPlace& place : span( layout.mPlaces ).subspan( cell.mFirst, cell.mCount ) )
            {
                const f32 away = glm::distance( eye, vec3( place.mWorld[3] ) );
                const auto& modelMaybe = models[place.mModel];
                if ( away >= scatter.mDistance or not modelMaybe )
                    continue;
                // The last of the way it grows out of the ground, rather than
                // is there at once.
                const f32 grown = 1.0f - glm::smoothstep( 0.88f, 1.0f, away / scatter.mDistance );
                if ( grown <= 0.01f )
                    continue;
                const mat4 world = glm::scale( place.mWorld, vec3( grown ) );
                Item item{ .mSource = mScattered[first + place.mModel],
                           .mModel = *modelMaybe,
                           .mObject = ObjectData{ .mModel = world,
                                                  // Turned and scaled evenly: as good for normals.
                                                  .mNormal = world,
                                                  .mTint = vec4( 1.0f ),
                                                  .mEntity = static_cast<u32>( scatter.mEntity ),
                                                  .mSkin = 0,
                                                  .mDecal = 0,
                                                  .mBends = 0 },
                           .mMin = vec3( numeric_limits<f32>::max() ),
                           .mMax = vec3( -numeric_limits<f32>::max() ),
                           .mCentre = vec3( 0.0f ),
                           .mRadius = 0,
                           .mScale = place.mScale * grown,
                           .mScattered = true,
                           .mImpostorMaybe = impostors[place.mModel] };
                Grow( item.mMin, item.mMax, world, modelMaybe->Min(), modelMaybe->Max() );
                item.mCentre = ( item.mMin + item.mMax ) * 0.5f;
                item.mRadius = glm::length( item.mMax - item.mMin ) * 0.5f;
                mBoundsMin = glm::min( mBoundsMin, item.mMin );
                mBoundsMax = glm::max( mBoundsMax, item.mMax );
                mItems.push_back( std::move( item ) );
            }
        }
    }
}

void Renderer::CollectSkyZones( const RenderScene& scene )
{
    mSkyZoneData.clear();
    for ( const RenderSkyZone& zone : scene.mSkyZones )
    {
        // The scale goes into the size, so distances in the box are meters.
        mat4 placed( 1.0f );
        vec3 half( 0.0f );
        for ( i32 axis = 0; axis < 3; ++axis )
        {
            const f32 scale = glm::length( vec3( zone.mWorld[axis] ) );
            half[axis] = abs( zone.mSize[axis] ) * scale * 0.5f;
            if ( scale > 0.0f )
                placed[axis] = zone.mWorld[axis] / scale;
        }
        placed[3] = zone.mWorld[3];
        // Flat, it holds nothing.
        if ( half.x <= 0.0f or half.y <= 0.0f or half.z <= 0.0f )
            continue;
        mSkyZoneData.push_back( SkyZoneData{ .mToZone = glm::inverse( placed ),
                                             .mHalf = half,
                                             .mFade = max( zone.mFade, 0.0f ),
                                             .mColor = zone.mColor,
                                             .mLight = zone.mLight } );
    }
    // The shader goes through them in order, the last having its way: a
    // zone within another comes after it.
    ranges::stable_sort( mSkyZoneData, ranges::greater{},
                         []( const SkyZoneData& zone ) { return zone.mHalf.x * zone.mHalf.y * zone.mHalf.z; } );
}

void Renderer::CollectDecals( RenderView& view, const RenderScene& scene, const mat4& viewProjection, ivec2 size )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Decals" );
    mDecalData.clear();
    mDecalDraws.clear();
    vector<OptRef<const RenderDecal>> decals;
    for ( const RenderDecal& decal : scene.mDecals )
        decals.push_back( decal );
    ranges::stable_sort( decals, {}, []( const OptRef<const RenderDecal>& decal ) { return decal->mOrder; } );
    // The skinned items by their entities, for the decals on skins.
    hmap<u32, u32> skins;
    if ( ranges::any_of( decals,
                         []( const OptRef<const RenderDecal>& decal ) { return decal->mSkinMaybe.has_value(); } ) )
        for ( u32 at = 0; at < mItems.size(); ++at )
            if ( not mItems[at].mModel.RestSkin().empty() )
                skins.emplace( static_cast<u32>( mItems[at].mSource.mEntity ), at );
    // What a decal may lie on, each one's box beside it: hundreds of marks over hundreds of things
    // are asked of it every frame, and the draws themselves are far apart in memory.
    struct Under
    {
        vec3 mMin{ 0.0f };
        u32 mDraw = 0;
        vec3 mMax{ 0.0f };
        u32 mItem = 0;
    };
    vector<Under> still;
    vector<Under> skinned;
    if ( not decals.empty() )
        for ( u32 at = 0; at < mDraws.size(); ++at )
        {
            const DrawCall& draw = mDraws[at];
            const Item& item = mItems[draw.mItem];
            if ( not draw.mMaterial.mTransparent and not draw.mMaterial.mCutout and item.mSource.mTakesDecals )
                ( draw.mSkinned ? skinned : still )
                    .push_back( Under{ .mMin = item.mMin, .mDraw = at, .mMax = item.mMax, .mItem = draw.mItem } );
        }
    const Frustum seen = FrustumOf( viewProjection );
    for ( const OptRef<const RenderDecal>& decal : decals )
    {
        // Where its box is asked: in the world, or on a skin as it was bound.
        const mat4 laid = glm::scale( decal->mWorld, decal->mSize );
        // Flat, it reaches nothing.
        if ( abs( glm::determinant( mat3( laid ) ) ) < 1e-14f )
            continue;
        // And where that is in the world.
        mat4 box = laid;
        opt<u32> wearerMaybe;
        if ( decal->mSkinMaybe )
        {
            const auto wearer = skins.find( static_cast<u32>( decal->mSkinMaybe->mEntity ) );
            if ( wearer == skins.end() or decal->mSkinMaybe->mJoint >= mItems[wearer->second].mModel.RestSkin().size() )
                continue;
            wearerMaybe = wearer->second;
            const Item& item = mItems[*wearerMaybe];
            // Other joints pull at the skin under it too: with room for that.
            box = item.mSource.mWorld * mSkinData[item.mObject.mSkin + decal->mSkinMaybe->mJoint] *
                  glm::scale( laid, vec3( 1.6f ) );
        }
        const auto materialMaybe = mMaterials->TryFor( decal->mMaterial );
        vec3 low( numeric_limits<f32>::max() );
        vec3 high( -numeric_limits<f32>::max() );
        Grow( low, high, box, vec3( -0.5f ), vec3( 0.5f ) );
        const bool inView = Overlaps( seen, low, high );
        if ( not materialMaybe )
        {
            view.mStats.mLoading += inView or view.mPreload ? 1 : 0;
            continue;
        }
        if ( not inView )
            continue;

        // Its part of the picture: around its corners, or all of it when one
        // is beside the eye or behind.
        vec2 least( 1.0f );
        vec2 most( -1.0f );
        const mat4 toClip = viewProjection * box;
        for ( u32 corner = 0; corner < 8; ++corner )
        {
            const vec4 clip =
                toClip * vec4( corner & 1 ? 0.5f : -0.5f, corner & 2 ? 0.5f : -0.5f, corner & 4 ? 0.5f : -0.5f, 1.0f );
            const bool ahead = clip.w > 1e-3f;
            const vec2 at = vec2( clip ) / clip.w;
            least = ahead ? glm::min( least, at ) : vec2( -1.0f );
            most = ahead ? glm::max( most, at ) : vec2( 1.0f );
            if ( not ahead )
                break;
        }
        const vec2 pixels( size );
        const vec2 from = glm::clamp( vec2( least.x, -most.y ) * 0.5f + 0.5f, 0.0f, 1.0f ) * pixels;
        const vec2 to = glm::clamp( vec2( most.x, -least.y ) * 0.5f + 0.5f, 0.0f, 1.0f ) * pixels;
        // So far off that there is nothing of it to see.
        if ( to.x - from.x < 0.5f or to.y - from.y < 0.5f )
            continue;

        const size_t before = mDecalDraws.size();
        for ( const Under& under : wearerMaybe ? skinned : still )
        {
            // A pose may take a skin out of its model's box: of skins it is the one that wears it.
            if ( wearerMaybe ? under.mItem != *wearerMaybe
                             : under.mMin.x > high.x or under.mMin.y > high.y or under.mMin.z > high.z or
                                   under.mMax.x < low.x or under.mMax.y < low.y or under.mMax.z < low.z )
                continue;
            mDecalDraws.push_back( DecalDraw{ .mMaterial = *materialMaybe,
                                              .mDraw = under.mDraw,
                                              .mObject = static_cast<u32>( mObjectData.size() ),
                                              .mMin = ivec2( glm::floor( from ) ),
                                              .mMax = ivec2( glm::ceil( to ) ) } );
            mObjectData.push_back( ObjectOf( mDraws[under.mDraw] ) );
            mObjectData.back().mDecal = static_cast<u32>( mDecalData.size() );
        }
        if ( mDecalDraws.size() > before )
            mDecalData.push_back( DecalData{ .mToBox = glm::inverse( laid ),
                                             .mTint = decal->mTint,
                                             .mFrom = glm::normalize( vec3( decal->mWorld[2] ) ),
                                             .mTurnedCos = cos( decal->mAngle ),
                                             .mCustom = decal->mCustom } );
    }
    view.mStats.mDecalDrawCalls = static_cast<u32>( mDecalDraws.size() );
}

void Renderer::DrawDecals( WGPURenderPassEncoder pass, ivec2 size ) const
{
    if ( mDecalDraws.empty() )
        return;
    for ( const DecalDraw& decal : mDecalDraws )
    {
        const DrawCall& draw = mDraws[decal.mDraw];
        const ivec2 part = decal.mMax - decal.mMin;
        wgpuRenderPassEncoderSetScissorRect( pass, static_cast<u32>( decal.mMin.x ), static_cast<u32>( decal.mMin.y ),
                                             static_cast<u32>( part.x ), static_cast<u32>( part.y ) );
        wgpuRenderPassEncoderSetPipeline(
            pass,
            decal.mMaterial.mDecalPipelines[( draw.mSkinned ? 2 : 0 ) + ( draw.mMaterial.mDoubleSided ? 1 : 0 )] );
        wgpuRenderPassEncoderSetBindGroup( pass, 2, decal.mMaterial.mDecalGroup.Get(), 0, nullptr );
        draw.mModel.Bind( pass );
        draw.mModel.Draw( pass, draw.mMesh, draw.mLod, decal.mObject, 1 );
    }
    wgpuRenderPassEncoderSetScissorRect( pass, 0, 0, static_cast<u32>( size.x ), static_cast<u32>( size.y ) );
}

u32 Renderer::LodOf( RenderView& view, const Item& item, u32 mesh, vec3 eye, f32 pixelsAtOne )
{
    const vector<GpuLod>& lods = item.mModel.Meshes()[mesh].mLods;
    RenderView::LodChoice alone;
    RenderView::LodChoice& choice =
        item.mScattered
            ? alone
            : view.mLods[( u64{ static_cast<u32>( item.mSource.mEntity ) } << 16 ) | ( item.mSource.mPart + mesh )];
    if ( choice.mFrame == view.mFrames )
        return choice.mLod;
    const u32 previous = choice.mFrame + 1 == view.mFrames ? choice.mLod : 0;
    // From the sphere's surface: inside it, or near, the full mesh.
    const f32 distance = max( glm::length( item.mCentre - eye ) - item.mRadius, 1e-3f );
    const f32 pixelsPerError = item.mScale * pixelsAtOne / distance;
    u32 lod = 0;
    for ( u32 level = static_cast<u32>( lods.size() ); level-- > 1; )
    {
        const f32 limit = mOptions.mLodPixels * ( level > previous ? 0.75f : 1.0f );
        if ( lods[level].mError * pixelsPerError <= limit )
        {
            lod = level;
            break;
        }
    }
    choice = RenderView::LodChoice{ .mLod = lod, .mFrame = view.mFrames };
    return lod;
}

Renderer::ObjectData Renderer::ObjectOf( const DrawCall& draw ) const
{
    if ( draw.mImpostor != ~0u )
        return mImpostorData[draw.mImpostor];
    ObjectData object = mItems[draw.mItem].mObject;
    // Its last byte is free (lit.wgsl's Object).
    object.mBends = draw.mMaterial.mBends | glm::packUnorm4x8( vec4( 0.0f, 0.0f, 0.0f, draw.mGone ) );
    return object;
}

f32 Renderer::ImpostorShare( const Item& item, vec3 eye, f32 pixelsAtOne ) const
{
    if ( not item.mImpostorMaybe )
        return 0.0f;
    const vec3 away = eye - item.mCentre;
    const f32 distance = max( glm::length( away ), 1e-3f );
    // Those from above are half as large, which counts by and by.
    const f32 up = glm::smoothstep( glm::radians( 12.0f ), glm::radians( 22.0f ), asin( away.y / distance ) );
    const f32 texel = item.mImpostorMaybe->mTexel * item.mScale * ( 1.0f + up );
    // Nearer than a few of its own sizes it would be seen to be flat, and to
    // who walks past its sides would change too quickly.
    const f32 from = max( { texel * pixelsAtOne / mOptions.mImpostorPixels, item.mRadius * 4.0f, cNearestImpostor } );
    return glm::smoothstep( from, from * 1.2f, distance );
}

Renderer::DrawCall Renderer::ImpostorOf( const Item& item, u32 at, vec4 from, f32 share )
{
    const GpuImpostor& impostor = *item.mImpostorMaybe;
    const mat4& world = item.mObject.mModel;
    const vec3 centre( world * vec4( impostor.mCentre, 1.0f ) );
    const vec3 toEye = vec3( from ) - centre * from.w;
    // Turned and scaled evenly: its transpose turns back.
    const vec3 toward = glm::normalize( glm::transpose( mat3( world ) ) * toEye );
    const auto [right, up] = RectangleFrom( toward );
    const ImpostorPictures pictures = PicturesFrom( toward );
    ObjectData object = item.mObject;
    object.mModel = mat4( world * vec4( right * impostor.mHalf.x, 0.0f ), world * vec4( up * impostor.mHalf.y, 0.0f ),
                          world * vec4( toward * impostor.mDepth, 0.0f ), vec4( centre, 1.0f ) );
    // As impostor.wgsl takes them.
    object.mTint = world[3];
    object.mSkin = pictures.mFirst | pictures.mSecond << 8 | static_cast<u32>( pictures.mShare * 255.0f + 0.5f ) << 16;
    object.mBends = impostor.mMaterial.mBends | glm::packUnorm4x8( vec4( 0.0f, 0.0f, 0.0f, share ) );
    mImpostorData.push_back( object );
    return DrawCall{ .mModel = mImpostors->Rectangle(),
                     .mMaterial = impostor.mMaterial,
                     .mMesh = 0,
                     .mLod = 0,
                     .mItem = at,
                     .mDistance = glm::dot( toEye, toEye ),
                     .mSkinned = false,
                     .mGone = 0,
                     .mImpostor = static_cast<u32>( mImpostorData.size() - 1 ) };
}

WGPURenderPipeline Renderer::PipelineOf( const DrawCall& draw )
{
    return draw.mSkinned ? draw.mMaterial.mSkinnedPipeline : draw.mMaterial.mPipeline;
}

void Renderer::Order( const vector<DrawCall>& draws, vector<u32>& order, vector<Batch>& batches, bool shadow )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Render: order" );
    order.resize( draws.size() );
    for ( u32 draw = 0; draw < draws.size(); ++draw )
        order[draw] = draw;
    const auto opaqueEnd = stable_partition( order.begin(), order.end(),
                                             [&]( u32 draw ) { return not draws[draw].mMaterial.mTransparent; } );
    // The shadow's pipeline is one a kind of mesh, which the mesh says; the
    // materials do not matter there, but for one cut out.
    const auto keyOf = [&]( const DrawCall& draw ) {
        const bool any = shadow and not draw.mMaterial.mCutout;
        // Impostors last: what is nearer is there by then and hides them.
        return tuple<bool, WGPURenderPipeline, const GpuMaterial*, const GpuModel*, u32, u32>(
            draw.mImpostor != ~0u, any ? nullptr : PipelineOf( draw ), any ? nullptr : &draw.mMaterial, &draw.mModel,
            draw.mMesh, draw.mLod );
    };
    // Worked out once for each, and compared many times.
    vector<decltype( keyOf( draws.front() ) )> keys;
    keys.reserve( draws.size() );
    for ( const DrawCall& draw : draws )
        keys.push_back( keyOf( draw ) );
    // Of what is alike the nearest first, for the same.
    sort( order.begin(), opaqueEnd, [&]( u32 a, u32 b ) {
        const auto which = keys[a] <=> keys[b];
        return which != 0 ? which < 0 : draws[a].mDistance < draws[b].mDistance;
    } );
    sort( opaqueEnd, order.end(), [&]( u32 a, u32 b ) { return draws[a].mDistance > draws[b].mDistance; } );

    batches.clear();
    const size_t opaque = static_cast<size_t>( opaqueEnd - order.begin() );
    for ( size_t at = 0; at < order.size(); ++at )
    {
        const DrawCall& draw = draws[order[at]];
        const bool joins = not batches.empty() and at < opaque and keys[order[batches.back().mDraw]] == keys[order[at]];
        if ( joins )
            ++batches.back().mInstances;
        else
            batches.push_back(
                Batch{ .mDraw = at, .mFirstInstance = static_cast<u32>( mObjectData.size() ), .mInstances = 1 } );
        mObjectData.push_back( ObjectOf( draw ) );
    }
}

void Renderer::Draw( RenderView& view,
                     const RenderScene& scene,
                     const RenderCamera& camera,
                     const RenderTarget& target,
                     OptRef<const UiScene> uiMaybe )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Render: draw" );
    if ( target.mSize.x <= 0 or target.mSize.y <= 0 )
        return;
    scene.mSeenFrom.push_back( RenderEye{
        .mCamera = camera, .mAspect = static_cast<f32>( target.mSize.x ) / static_cast<f32>( target.mSize.y ) } );
    // No GPU is sure to have a texture larger.
    constexpr f32 cMostPixels = 8192.0f;
    const vec2 whole( target.mSize );
    const f32 scale = min( view.mScale, cMostPixels / max( whole.x, whole.y ) );
    const ivec2 drawn = glm::max( ivec2( glm::round( whole * scale ) ), ivec2( 1 ) );
    Resize( view, drawn );
    ++view.mFrames;
    ++mFrames;
    mMaterials->BeginFrame();
    mImpostors->BeginFrame();
    const vec3 eye( camera.mWorld[3] );
    Collect( scene, eye );
    CollectSkyZones( scene );

    const RenderSky sky = scene.mSkyMaybe.value_or( ToRenderSky( mOptions.mSky ) );
    const PostProcess effects = scene.mPostMaybe.value_or( cNoEffects );
    const bool occluded = mOptions.mAmbientOcclusion and effects.mAmbientOcclusion > 0.0f;
    // What the surfaces read it through is made again with it.
    if ( mOcclusion->Fit( view.mOcclusion, drawn, occluded ) )
        view.mSkyLight.mGroup = {};
    // What stands in the sky as the sun.
    const auto shown = ranges::find( scene.mLights, RenderLightKind::Directional, &RenderLight::mKind );
    const OptRef<const RenderLight> sunMaybe =
        shown == scene.mLights.end() ? OptRef<const RenderLight>() : OptRef<const RenderLight>( *shown );
    MakeLightGrid( mLightGrid, scene.mLights, camera,
                   static_cast<f32>( target.mSize.x ) / static_cast<f32>( target.mSize.y ) );
    FrameUniforms frame{ .mViewProjection = ViewProjection( camera, target.mSize ),
                         .mWind = ToWindData( scene.mWindMaybe ),
                         .mCameraPosition = eye,
                         .mLightCount = static_cast<u32>( scene.mLights.size() ),
                         .mTime = scene.mTime,
                         .mSkyLight = sky.mLight,
                         .mSkyZoneCount = static_cast<u32>( mSkyZoneData.size() ),
                         .mOccluded = occluded ? 1u : 0u,
                         .mLightWords = mLightGrid.mWords,
                         .mLightSlices = mLightGrid.mSlicesPerDoubling,
                         .mPadding = {},
                         .mFog = ToFogData( scene.mFogMaybe, sunMaybe ) };
    // Where nothing stands in its light's way, the sun's glow is right as it
    // is.
    const f32 lampGlow = scene.mFogMaybe ? max( scene.mFogMaybe->mLampGlow, 0.0f ) : 0.0f;
    const bool lamps = lampGlow > 0.0f and ranges::any_of( scene.mLights, []( const RenderLight& light ) {
                           return light.mKind != RenderLightKind::Directional;
                       } );
    const bool shafts = mOptions.mLightShafts and frame.mFog.mDensity > 0.0f and
                        ( lamps or ( frame.mFog.mGlow != vec3( 0.0f ) and sunMaybe->mShadows ) );
    frame.mFog.mVolume = shafts ? GpuFogVolume::cRange : 0.0f;
    ChooseShadows( scene, camera, static_cast<f32>( target.mSize.x ) / static_cast<f32>( target.mSize.y ),
                   frame.mViewProjection );
    const span<ShadowPass> shadowPasses( mShadowPasses.data(), mShadowViewData.size() );

    // What the camera sees, each mesh at its level; what each shadow view
    // sees, a level coarser - a shadow's edge hides more than a surface does.
    const Frustum seen = FrustumOf( frame.mViewProjection );
    vector<Frustum> lit;
    for ( const ShadowPass& shadow : shadowPasses )
    {
        lit.push_back( FrustumOf( shadow.mViewProjection ) );
    }
    const f32 pixelsAtOne = static_cast<f32>( drawn.y ) / ( 2.0f * tan( camera.mFov * 0.5f ) );
    // Still air is as good as none, whatever its time.
    const span<const byte> wind =
        frame.mWind.mStrength > 0.0f ? span<const byte>( AsBytes( frame.mWind ) ) : span<const byte>();
    mDraws.clear();
    mImpostorData.clear();
    view.mStats = RenderStats();
    view.mStats.mItems = static_cast<u32>( mItems.size() );
    view.mStats.mLoading = static_cast<u32>( ranges::count_if(
        scene.mItems, []( const RenderItem& item ) { return item.mModel.State() == AssetState::Loading; } ) );
    if ( view.mPreload )
        for ( const RenderItem& kind : mScattered )
            for ( const AssetRef<MaterialAsset>& materialRef : kind.mMaterials )
                view.mStats.mLoading += mMaterials->TryFor( materialRef ) ? 0 : 1;
    if ( view.mPreload )
        view.mStats.mLoading += mImpostors->Waiting() ? 1 : 0;
    view.mStats.mShadowViews = static_cast<u32>( shadowPasses.size() );
    view.mStats.mLightShafts = shafts;
    for ( u32 at = 0; at < mItems.size(); ++at )
    {
        const Item& item = mItems[at];
        const bool inView = Overlaps( seen, item.mMin, item.mMax );
        mCastsInto.clear();
        if ( item.mSource.mCastsShadows )
            for ( u32 shadow = 0; shadow < lit.size(); ++shadow )
                if ( shadowPasses[shadow].mExcept != item.mSource.mEntity and
                     Overlaps( lit[shadow], item.mMin, item.mMax ) and
                     ( shadowPasses[shadow].mKind == ShadowKind::Sun or
                       LampReaches( scene.mLights[shadowPasses[shadow].mLight], item.mMin, item.mMax ) ) )
                    mCastsInto.push_back( shadow );
        const vector<GpuMesh>& meshes = item.mModel.Meshes();
        const auto materialOf = [&]( u32 mesh ) {
            const AssetRef<MaterialAsset> none;
            const auto& materials = item.mSource.mMaterials;
            return mMaterials->TryFor( mesh < materials.size() ? materials[mesh] : none );
        };
        if ( not inView and mCastsInto.empty() )
        {
            if ( view.mPreload )
                for ( u32 mesh = 0; mesh < meshes.size(); ++mesh )
                    view.mStats.mLoading += materialOf( mesh ) ? 0 : 1;
            continue;
        }
        view.mStats.mVisible += inView ? 1 : 0;
        const vec3 toItem = item.mCentre - eye;
        // Picked, or with a line around it, it is itself: its rectangle is
        // more than there is of it.
        const bool itself = view.mPickWanted or ranges::contains( view.mOutline.mEntities, item.mSource.mEntity );
        const f32 pictured = itself ? 0.0f : ImpostorShare( item, eye, pixelsAtOne );
        if ( pictured > 0.0f and inView )
        {
            mDraws.push_back( ImpostorOf( item, at, vec4( eye, 1.0f ), pictured ) );
            ++view.mStats.mImpostors;
        }
        // Its shadow does not dissolve: it is one or the other's.
        if ( pictured >= 0.5f )
            erase_if( mCastsInto, [&]( u32 shadow ) {
                const vec4 from = shadowPasses[shadow].mFrom;
                if ( glm::length( vec3( from ) - item.mCentre * from.w ) <= item.mRadius * 2.0f and from.w > 0.0f )
                    return false;
                const DrawCall cast = ImpostorOf( item, at, from, 1.0f );
                Cast( shadowPasses[shadow], cast, PrintOf( cast, wind, frame.mTime ) );
                return true;
            } );
        const bool whole = pictured < 1.0f;
        if ( not( inView and whole ) and mCastsInto.empty() )
            continue;
        for ( u32 mesh = 0; mesh < meshes.size(); ++mesh )
        {
            const auto materialMaybe = materialOf( mesh );
            if ( not materialMaybe )
            {
                ++view.mStats.mLoading;
                continue;
            }
            const GpuMaterial& material = *materialMaybe;
            const u32 lod = LodOf( view, item, mesh, eye, pixelsAtOne );
            const DrawCall draw{ .mModel = item.mModel,
                                 .mMaterial = material,
                                 .mMesh = mesh,
                                 .mLod = lod,
                                 .mItem = at,
                                 .mDistance = glm::dot( toItem, toItem ),
                                 .mSkinned = meshes[mesh].mSkinned };
            if ( inView and whole )
            {
                mDraws.push_back( draw );
                mDraws.back().mGone = pictured;
            }
            // What is transparent casts no shadow.
            if ( not material.mTransparent and not mCastsInto.empty() )
            {
                DrawCall cast = draw;
                cast.mLod = min( lod + 1, static_cast<u32>( meshes[mesh].mLods.size() - 1 ) );
                const u64 print = PrintOf( cast, wind, frame.mTime );
                for ( const u32 shadow : mCastsInto )
                    Cast( shadowPasses[shadow], cast, print );
            }
        }
    }
    const bool placedAnew = PlaceShadows( shadowPasses );
    mParticles->Prepare( scene, eye, [&]( vec3 low, vec3 high ) { return Overlaps( seen, low, high ); }, mAssets );
    // The debug drawing's lines, in linear light.
    mLineData.clear();
    for ( const DebugLine& line : scene.mLines )
    {
        const vec4 color = ToLinear( line.mColor );
        mLineData.push_back( LineVertex{ .mPosition = line.mFrom, .mColor = color } );
        mLineData.push_back( LineVertex{ .mPosition = line.mTo, .mColor = color } );
    }
    if ( not mLineData.empty() )
    {
        Fit( mLineVertices, mLineData.size() * sizeof( LineVertex ), "debug lines", WGPUBufferUsage_Vertex );
        mLineVertices.Write( mGpu, 0, AsBytes( mLineData ) );
    }

    // Choices for meshes no longer drawn go.
    erase_if( view.mLods, [&]( const auto& choice ) { return choice.second.mFrame + 1 < view.mFrames; } );

    mObjectData.clear();
    Order( mDraws, mOrder, mBatches, false );
    for ( ShadowPass& shadow : shadowPasses )
    {
        if ( shadow.mKept )
            continue;
        ++view.mStats.mShadowViewsDrawn;
        Order( shadow.mDraws, shadow.mOrder, shadow.mBatches, true );
        view.mStats.mShadowDrawCalls += static_cast<u32>( shadow.mBatches.size() );
    }
    view.mStats.mDrawCalls = static_cast<u32>( mBatches.size() );
    for ( const Batch& batch : mBatches )
    {
        const DrawCall& draw = mDraws[mOrder[batch.mDraw]];
        view.mStats.mInstances += batch.mInstances;
        view.mStats.mTriangles +=
            u64{ draw.mModel.Meshes()[draw.mMesh].mLods[draw.mLod].mIndexCount / 3 } * batch.mInstances;
    }

    mOutlined.clear();
    if ( not view.mOutline.mEntities.empty() )
        for ( u32 at = 0; at < mDraws.size(); ++at )
            if ( ranges::contains( view.mOutline.mEntities, mItems[mDraws[at].mItem].mSource.mEntity ) )
            {
                mOutlined.emplace_back( at, static_cast<u32>( mObjectData.size() ) );
                mObjectData.push_back( ObjectOf( mDraws[at] ) );
            }

    CollectDecals( view, scene, frame.mViewProjection, drawn );

    mLightData.clear();
    for ( const RenderLight& sceneLight : scene.mLights )
    {
        const LightShadow& shadow = mLightShadows[mLightData.size()];
        mLightData.push_back( LightData{ .mPosition = sceneLight.mPosition,
                                         .mRange = sceneLight.mRange,
                                         .mDirection = sceneLight.mDirection,
                                         .mInnerCos = sceneLight.mInnerCos,
                                         .mRadiance = sceneLight.mRadiance,
                                         .mOuterCos = sceneLight.mOuterCos,
                                         .mDirectional = sceneLight.mKind == RenderLightKind::Directional ? 1u : 0u,
                                         .mShadowFirst = shadow.mFirst,
                                         .mShadowCount = shadow.mCount,
                                         .mFogShare = sceneLight.mFogShare,
                                         .mShadowShare = shadow.mShare } );
    }

    bool grown = Fit( mLights, max<u64>( mLightData.size(), 1 ) * sizeof( LightData ), "lights" );
    grown = Fit( mLightBits, max<u64>( mLightGrid.mBits.size(), 1 ) * sizeof( u32 ), "light grid" ) or grown;
    grown = Fit( mObjects, max<u64>( mObjectData.size(), 1 ) * sizeof( ObjectData ), "objects" ) or grown;
    grown = Fit( mSkins, max<u64>( mSkinData.size(), 1 ) * sizeof( mat4 ), "skins" ) or grown;
    grown = Fit( mSkyZones, max<u64>( mSkyZoneData.size(), 1 ) * sizeof( SkyZoneData ), "sky zones" ) or grown;
    grown = Fit( mDecals, max<u64>( mDecalData.size(), 1 ) * sizeof( DecalData ), "decals" ) or grown;
    grown = placedAnew or grown;
    grown = mFogVolume->Fit( shafts ) or grown;
    mUiBatches.clear();
    if ( uiMaybe )
    {
        PrepareUi( *uiMaybe, frame.mViewProjection, target.mSize );
        grown = Fit( mUiCanvases, max<u64>( mUiCanvasData.size(), 1 ) * sizeof( mat4 ), "ui canvases" ) or grown;
        Fit( mUiVertices, max<u64>( mUiVertexData.size(), 1 ) * sizeof( UiVertex ), "ui vertices",
             WGPUBufferUsage_Vertex );
    }
    if ( grown )
        MakeBindGroups();
    mFrame.Write( mGpu, 0, AsBytes( frame ) );
    FrameUniforms seenByLight = frame;
    for ( size_t shadow = 0; shadow < shadowPasses.size(); ++shadow )
    {
        seenByLight.mViewProjection = shadowPasses[shadow].mViewProjection;
        mShadowFrame.Write( mGpu, shadow * cUniformStride, AsBytes( seenByLight ) );
    }
    const u64 cameraSlot = mShadowPasses.size() * cUniformStride;
    if ( occluded )
        mShadowFrame.Write( mGpu, cameraSlot, AsBytes( frame ) );
    if ( not mShadowViewData.empty() )
        mShadowViews.Write( mGpu, 0, AsBytes( mShadowViewData ) );
    if ( not mLightData.empty() )
    {
        mLights.Write( mGpu, 0, AsBytes( mLightData ) );
        mLightBits.Write( mGpu, 0, AsBytes( mLightGrid.mBits ) );
    }
    if ( not mObjectData.empty() )
        mObjects.Write( mGpu, 0, AsBytes( mObjectData ) );
    if ( not mSkinData.empty() )
        mSkins.Write( mGpu, 0, AsBytes( mSkinData ) );
    if ( not mSkyZoneData.empty() )
        mSkyZones.Write( mGpu, 0, AsBytes( mSkyZoneData ) );
    if ( not mDecalData.empty() )
        mDecals.Write( mGpu, 0, AsBytes( mDecalData ) );
    if ( not mUiCanvasData.empty() and uiMaybe )
        mUiCanvases.Write( mGpu, 0, AsBytes( mUiCanvasData ) );
    if ( not mUiVertexData.empty() and uiMaybe )
        mUiVertices.Write( mGpu, 0, AsBytes( mUiVertexData ) );

    const GpuCommandEncoderHandle encoder( wgpuDeviceCreateCommandEncoder( mGpu.Device(), nullptr ) );
    {
        const function<bool( vec3, vec3 )> inView = [&]( vec3 low, vec3 high ) { return Overlaps( seen, low, high ); };
        view.mStats.mWaters = mWater->Prepare( scene, eye, camera.mNear, inView );
        view.mStats.mGrassBlades = mGrass->Prepare(
            encoder.Get(), view.mGrass, scene,
            GpuGrass::Seen{ .mEye = eye, .mInView = inView, .mPixel = 1.0f / pixelsAtOne, .mShare = mOptions.mGrass },
            mAssets );
    }
    const bool water = view.mStats.mWaters > 0 or mWater->Under();
    // What the water and soft particles look at.
    const bool behind = water or mParticles->Soft();
    // The way each point of the screen looks: the camera's turn alone.
    RenderCamera turned = camera;
    turned.mWorld[3] = vec4( 0.0f, 0.0f, 0.0f, 1.0f );
    const mat4 screenToDirection = glm::inverse( ViewProjection( turned, target.mSize ) );
    mSky->Prepare( encoder.Get(), view.mSkyLight, sky, screenToDirection, frame.mFog, eye.y,
                   mOcclusion->Map( view.mOcclusion ), mFogVolume->View(), sunMaybe );
    // The calls: with their materials, or - a shadow's, the depth's - with
    // `plain`'s pipelines, and then the opaque alone, which are first.
    const auto drawBatches = [&]( WGPURenderPassEncoder pass, const vector<DrawCall>& draws, const vector<u32>& order,
                                  span<const Batch> batches,
                                  const function<WGPURenderPipeline( const DrawCall& )>& plain ) {
        OptRef<const GpuModel> boundModel;
        OptRef<const GpuMaterial> boundMaterial;
        WGPURenderPipeline boundPipeline = nullptr;
        for ( const Batch& batch : batches )
        {
            const DrawCall& draw = draws[order[batch.mDraw]];
            if ( plain and draw.mMaterial.mTransparent )
                break;
            const WGPURenderPipeline pipeline = plain ? plain( draw ) : PipelineOf( draw );
            if ( boundPipeline != pipeline )
            {
                wgpuRenderPassEncoderSetPipeline( pass, pipeline );
                boundPipeline = pipeline;
            }
            if ( ( not plain or draw.mMaterial.mCutout ) and
                 boundMaterial != OptRef<const GpuMaterial>( draw.mMaterial ) )
            {
                wgpuRenderPassEncoderSetBindGroup( pass, 2, draw.mMaterial.mGroup.Get(), 0, nullptr );
                boundMaterial = draw.mMaterial;
            }
            if ( boundModel != OptRef<const GpuModel>( draw.mModel ) )
            {
                draw.mModel.Bind( pass );
                boundModel = draw.mModel;
            }
            draw.mModel.Draw( pass, draw.mMesh, draw.mLod, batch.mFirstInstance, batch.mInstances );
        }
    };

    for ( size_t shadow = 0; shadow < shadowPasses.size(); ++shadow )
    {
        const ShadowPass& drawn = shadowPasses[shadow];
        if ( drawn.mKept )
            continue;
        WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
        depth.view = mShadowMaps[static_cast<size_t>( drawn.mKind )].mLayers[drawn.mLayer].mView.Get();
        depth.depthLoadOp = WGPULoadOp_Clear;
        depth.depthStoreOp = WGPUStoreOp_Store;
        depth.depthClearValue = 0.0f;
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.label = ToGpuString( "shadow" );
        descriptor.depthStencilAttachment = &depth;
        descriptor.timestampWrites = mGpu.TimePass( drawn.mKind == ShadowKind::Sun    ? "shadow of the sun"
                                                    : drawn.mKind == ShadowKind::Spot ? "shadow of a spot light"
                                                                                      : "shadow of a point light" );
        const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder.Get(), &descriptor ) );
        const u32 offset = static_cast<u32>( shadow * cUniformStride );
        wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, mShadowFrameGroup.Get(), 1, &offset );
        wgpuRenderPassEncoderSetBindGroup( pass.Get(), 1, mObjectsGroup.Get(), 0, nullptr );
        drawBatches( pass.Get(), drawn.mDraws, drawn.mOrder, drawn.mBatches, [&]( const DrawCall& draw ) {
            const size_t kind = draw.mSkinned ? 1 : 0;
            return draw.mMaterial.mCutout ? draw.mMaterial.mShadowPipelines[kind] : mShadowPipelines[kind].Get();
        } );
        wgpuRenderPassEncoderEnd( pass.Get() );
    }

    if ( shafts )
        mFogVolume->Draw( encoder.Get(), mFogFrameGroup.Get(), mObjectsGroup.Get(), screenToDirection, lampGlow );

    if ( occluded )
    {
        {
            const GpuRenderPassHandle pass = mOcclusion->BeginDepth( encoder.Get(), view.mOcclusion );
            const u32 offset = static_cast<u32>( cameraSlot );
            wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, mShadowFrameGroup.Get(), 1, &offset );
            wgpuRenderPassEncoderSetBindGroup( pass.Get(), 1, mObjectsGroup.Get(), 0, nullptr );
            drawBatches( pass.Get(), mDraws, mOrder, mBatches, [&]( const DrawCall& draw ) {
                if ( draw.mMaterial.mCutout )
                    return draw.mMaterial.mDepthPipelines[draw.mSkinned ? 1 : 0];
                return mDepthPipelines[( draw.mSkinned ? 2 : 0 ) + ( draw.mMaterial.mDoubleSided ? 1 : 0 )].Get();
            } );
            wgpuRenderPassEncoderEnd( pass.Get() );
        }
        mOcclusion->Draw( encoder.Get(), view.mOcclusion, Projection( camera, target.mSize ), effects );
    }

    {
        const vec4 background = ToLinear( view.mBackgroundMaybe.value_or( Color() ) );
        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        // The samples become the picture after (GpuPost).
        color.view = view.mSamples ? view.mSamples.View() : view.mHdr.View();
        color.loadOp = WGPULoadOp_Clear;
        color.storeOp = WGPUStoreOp_Store;
        color.clearValue = WGPUColor{ background.r, background.g, background.b, 1.0 };
        WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
        depth.view = view.mDepth.View();
        depth.depthLoadOp = WGPULoadOp_Clear;
        depth.depthStoreOp = behind ? WGPUStoreOp_Store : WGPUStoreOp_Discard;
        depth.depthClearValue = 0.0f;
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.label = ToGpuString( "surfaces" );
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &color;
        descriptor.depthStencilAttachment = &depth;
        descriptor.timestampWrites = mGpu.TimePass( "surfaces" );
        GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder.Get(), &descriptor ) );
        if ( not view.mBackgroundMaybe )
            mSky->Draw( pass.Get(), view.mSkyLight );
        const auto setGroups = [&] {
            wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, mFrameGroup.Get(), 0, nullptr );
            wgpuRenderPassEncoderSetBindGroup( pass.Get(), 1, mObjectsGroup.Get(), 0, nullptr );
            wgpuRenderPassEncoderSetBindGroup( pass.Get(), 3, view.mSkyLight.mGroup.Get(), 0, nullptr );
        };
        setGroups();
        // The decals over what is opaque, the transparent over them both.
        const span<const Batch> batches( mBatches );
        const auto opaque = static_cast<size_t>( ranges::count_if(
            batches, [&]( const Batch& batch ) { return not mDraws[mOrder[batch.mDraw]].mMaterial.mTransparent; } ) );
        drawBatches( pass.Get(), mDraws, mOrder, batches.first( opaque ), {} );
        DrawDecals( pass.Get(), drawn );
        mGrass->Draw( pass.Get() );
        if ( behind )
        {
            // They look at what is drawn so far: a pass of its own copies
            // that, and another goes on with the picture.
            wgpuRenderPassEncoderEnd( pass.Get() );
            mWater->Copy( encoder.Get(), view.mWater, view.mSamples ? view.mSamples : view.mHdr, view.mDepth,
                          Projection( camera, target.mSize ), water );
            color.loadOp = WGPULoadOp_Load;
            depth.depthLoadOp = WGPULoadOp_Undefined;
            depth.depthStoreOp = WGPUStoreOp_Undefined;
            depth.depthReadOnly = true;
            descriptor.label = ToGpuString( "surfaces over what is behind" );
            descriptor.timestampWrites = mGpu.TimePass( "surfaces over what is behind" );
            pass = GpuRenderPassHandle( wgpuCommandEncoderBeginRenderPass( encoder.Get(), &descriptor ) );
            setGroups();
            if ( water )
                mWater->Draw( pass.Get(), view.mWater );
        }
        drawBatches( pass.Get(), mDraws, mOrder, batches.subspan( opaque ), {} );
        mParticles->Draw( pass.Get(), behind ? view.mWater.mBehind.View() : nullptr );
        if ( not mLineData.empty() )
        {
            wgpuRenderPassEncoderSetPipeline( pass.Get(), mLinePipeline.Get() );
            wgpuRenderPassEncoderSetVertexBuffer( pass.Get(), 0, mLineVertices.Get(), 0, WGPU_WHOLE_SIZE );
            wgpuRenderPassEncoderDraw( pass.Get(), static_cast<u32>( mLineData.size() ), 1, 0, 0 );
        }
        DrawUi( pass.Get(), true, mUiWorldPipeline.Get() );
        wgpuRenderPassEncoderEnd( pass.Get() );
    }

    const bool picking = view.mPickWanted.has_value();
    if ( picking )
        EncodePick( view, encoder.Get(), target.mSize );

    if ( not mOutlined.empty() )
        EncodeOutline( view, encoder.Get(), target.mSize );

    mPost->Prepare( encoder.Get(), view.mPost, view.mSamples, view.mHdr, effects );
    {
        WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
        color.view = target.mView;
        color.loadOp = WGPULoadOp_Clear;
        color.storeOp = WGPUStoreOp_Store;
        color.clearValue = WGPUColor{ 0.0, 0.0, 0.0, 1.0 };
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.label = ToGpuString( "tonemap" );
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &color;
        descriptor.timestampWrites = mGpu.TimePass( "tonemap" );
        const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder.Get(), &descriptor ) );
        mPost->Draw( pass.Get(), view.mPost, target.mFormat );
        if ( not mOutlined.empty() )
            mOutline->Draw( pass.Get(), view.mOutline, target.mFormat );
        // The screen's UI over the picture, in its own colors.
        DrawUi( pass.Get(), false, UiScreenFor( target.mFormat ) );
        wgpuRenderPassEncoderEnd( pass.Get() );
    }
    mGpu.Submit( encoder );

    // Mapped once the GPU has done what was submitted; the answer comes at
    // a Poll.
    if ( picking )
    {
        view.mPicking = CreateRef<RenderView::PickState>();
        WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
        callback.mode = WGPUCallbackMode_AllowProcessEvents;
        callback.callback = &OnPickMapped;
        callback.userdata1 = CreateScope<Ref<RenderView::PickState>>( view.mPicking ).release();
        wgpuBufferMapAsync( view.mPickBuffer.Get(), WGPUMapMode_Read, 0, static_cast<size_t>( cPickBytes ), callback );
    }
}
}
