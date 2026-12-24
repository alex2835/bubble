#include "gpu_grass.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/gpu_binding.hpp"
#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/gpu/shaders.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "gpu_materials.hpp"

namespace bubble
{
// grass.wgsl's Field.
struct GpuGrass::Uniforms
{
    vec3 mLow{ 0.0f };
    f32 mTile = 0;
    vec3 mSize{ 0.0f };
    f32 mBlades = 0;
    vec3 mColor{ 0.0f };
    f32 mHeight = 0;
    vec3 mRootColor{ 0.0f };
    f32 mWidth = 0;
    vec2 mWindWay{ 1.0f, 0.0f };
    vec2 mWindTravel{ 0.0f };
    f32 mWindStrength = 0;
    f32 mGusts = 0;
    f32 mGustSize = 1;
    f32 mTime = 0;
    f32 mNear = 0;
    f32 mFar = 0;
    f32 mVariation = 0;
    f32 mLeastUp = 0;
    f32 mPixel = 0;
    array<f32, 3> mPadding{};
};

namespace
{
// Kept in step with grass.wgsl: an index is a blade times 16, a row of four
// times 2, a side.
constexpr u32 cBladesOfChunk = 64;
constexpr u32 cIndicesOfBlade = 16;
// The rows a blade has at each level of detail: near, farther, far.
constexpr array<u32, 3> cRowSteps{ 1, 2, 4 };
// Out to where each of the first two is drawn, in meters.
constexpr array<f32, 2> cLevelEnds{ 14.0f, 45.0f };
constexpr f32 cTile = 4.0f;
// All the blades out to here, fewer and fewer beyond.
constexpr f32 cNear = 14.0f;
// More tiles each way would be a day of counting: they are made larger.
constexpr f32 cMostTiles = 256.0f;
constexpr f32 cMostBladesOfTile = 65536.0f;
constexpr f32 cGroundTexel = 0.2f;
constexpr i32 cMostGroundTexels = 2048;

u32 TrianglesOf( u32 level )
{
    // Two a row but at the tip.
    return 4 / cRowSteps[level] * 2 - 1;
}

vector<u32> BladeIndices()
{
    vector<u32> indices;
    for ( const u32 step : cRowSteps )
        for ( u32 blade = 0; blade < cBladesOfChunk; ++blade )
            for ( u32 row = 0; row < 4; row += step )
            {
                const u32 low = blade * cIndicesOfBlade + row * 2;
                const u32 high = low + step * 2;
                indices.insert( indices.end(), { low, low + 1, high } );
                if ( row + step < 4 )
                    indices.insert( indices.end(), { high, low + 1, high + 1 } );
            }
    return indices;
}

// As grass.wgsl's kept_at.
f32 KeptAt( f32 distance, f32 near, f32 far )
{
    const f32 thinner = pow( min( near / max( distance, 1e-3f ), 1.0f ), 1.5f );
    return thinner * ( 1.0f - glm::smoothstep( 0.6f, 1.0f, distance / far ) );
}

// Each tile's own, whatever ground is about it.
u32 SeedOf( ivec2 tile )
{
    return static_cast<u32>( tile.x ) * 73856093u ^ static_cast<u32>( tile.y ) * 19349663u;
}
}

GpuGrass::GpuGrass( Gpu& gpu,
                    WGPUBindGroupLayout frame,
                    WGPUBindGroupLayout objects,
                    WGPUBindGroupLayout skyLight,
                    u32 samples )
    : mGpu( gpu )
{
    static_assert( sizeof( Uniforms ) == 128 );
    static_assert( offsetof( Uniforms, mWindWay ) == 64 );
    static_assert( offsetof( Uniforms, mNear ) == 96 );
    static_assert( sizeof( Chunk ) == 16 );
    mShader = CreateShader(
        gpu,
        format( "{}\n{}\n{}", EngineShader( "lit.wgsl" ), EngineShader( "fog.wgsl" ), EngineShader( "grass.wgsl" ) ),
        "grass.wgsl" );
    mGroundShader = CreateShader( gpu, EngineShader( "grass_ground.wgsl" ), "grass_ground.wgsl" );
    WGPUBindGroupLayoutEntry ground = TextureEntry( 2, WGPUTextureSampleType_Depth );
    ground.visibility = WGPUShaderStage_Vertex;
    mLayout = CreateLayout(
        gpu, "grass",
        vector<WGPUBindGroupLayoutEntry>{
            BufferEntry( 0, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform ),
            BufferEntry( 1, WGPUShaderStage_Vertex, WGPUBufferBindingType_ReadOnlyStorage ), ground } );
    mGroundLayout = CreateLayout(
        gpu, "grass ground",
        vector<WGPUBindGroupLayoutEntry>{ BufferEntry( 0, WGPUShaderStage_Vertex, WGPUBufferBindingType_Uniform ) } );
    mPipeline =
        CreateRenderPipeline( gpu, GpuPipelineOptions{ .mLabel = "grass",
                                                       .mShader = mShader.Get(),
                                                       .mVertexEntry = "vs_blade",
                                                       .mFragmentEntry = "fs_blade",
                                                       .mBindGroupLayouts = { frame, objects, mLayout.Get(), skyLight },
                                                       .mVertexBuffers = {},
                                                       .mColorFormat = cHdrFormat,
                                                       .mDepth = GpuDepthOptions{ .mFormat = cDepthFormat },
                                                       .mTopology = WGPUPrimitiveTopology_TriangleList,
                                                       .mCullMode = WGPUCullMode_None,
                                                       .mBlend = false,
                                                       .mSamples = samples } );
    mGroundPipeline =
        CreateRenderPipeline( gpu, GpuPipelineOptions{ .mLabel = "grass ground",
                                                       .mShader = mGroundShader.Get(),
                                                       .mVertexEntry = "vs_main",
                                                       .mFragmentEntry = "",
                                                       .mBindGroupLayouts = { mGroundLayout.Get() },
                                                       .mVertexBuffers = { ModelVertexLayout() },
                                                       .mColorFormat = WGPUTextureFormat_Undefined,
                                                       .mDepth = GpuDepthOptions{ .mFormat = cDepthFormat },
                                                       .mTopology = WGPUPrimitiveTopology_TriangleList,
                                                       .mCullMode = WGPUCullMode_None,
                                                       .mBlend = false } );
    mIndices = GpuBuffer( gpu, WGPUBufferUsage_Index, AsBytes( BladeIndices() ), "grass blades" );
}

GpuGrass::~GpuGrass() = default;

void GpuGrass::DrawGround( WGPUCommandEncoder encoder,
                           RenderView::GrassGround& ground,
                           const GpuModel& model,
                           const mat4& world ) const
{
    vec3 low( numeric_limits<f32>::max() );
    vec3 high( -numeric_limits<f32>::max() );
    for ( u32 corner = 0; corner < 8; ++corner )
    {
        const vec3 local( corner & 1 ? model.Max().x : model.Min().x, corner & 2 ? model.Max().y : model.Min().y,
                          corner & 4 ? model.Max().z : model.Min().z );
        const vec3 point = vec3( world * vec4( local, 1.0f ) );
        low = glm::min( low, point );
        high = glm::max( high, point );
    }
    ground.mLow = low;
    ground.mSize = glm::max( high - low, vec3( 0.01f ) );
    const ivec2 texels = glm::clamp( ivec2( glm::ceil( vec2( ground.mSize.x, ground.mSize.z ) / cGroundTexel ) ),
                                     ivec2( 2 ), ivec2( cMostGroundTexels ) );
    ground.mHeights = GpuTexture(
        mGpu, GpuTextureOptions{ .mSize = texels,
                                 .mMips = 1,
                                 .mFormat = cDepthFormat,
                                 .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                 .mLabel = "grass ground" } );
    // X to the right, Z down the picture, the highest the nearest: 0.01 at
    // the box's bottom, 0.99 at its top, 0 where there is nothing.
    mat4 above( 0.0f );
    above[0][0] = 2.0f / ground.mSize.x;
    above[1][2] = 0.98f / ground.mSize.y;
    above[2][1] = -2.0f / ground.mSize.z;
    above[3] = vec4( -1.0f - 2.0f * low.x / ground.mSize.x, 1.0f + 2.0f * low.z / ground.mSize.z,
                     0.01f - 0.98f * low.y / ground.mSize.y, 1.0f );
    // The pass keeps them till it is done.
    const GpuBuffer uniforms( mGpu, WGPUBufferUsage_Uniform, AsBytes( above * world ), "grass ground" );
    const GpuBindGroupHandle group = CreateGroup( mGpu, "grass ground", mGroundLayout.Get(),
                                                  vector<WGPUBindGroupEntry>{ BufferBinding( 0, uniforms ) } );
    WGPURenderPassDepthStencilAttachment depth = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
    depth.view = ground.mHeights.View();
    depth.depthLoadOp = WGPULoadOp_Clear;
    depth.depthStoreOp = WGPUStoreOp_Store;
    depth.depthClearValue = 0.0f;
    WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    descriptor.label = ToGpuString( "grass ground" );
    descriptor.depthStencilAttachment = &depth;
    const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder, &descriptor ) );
    wgpuRenderPassEncoderSetPipeline( pass.Get(), mGroundPipeline.Get() );
    wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, group.Get(), 0, nullptr );
    model.Bind( pass.Get() );
    for ( size_t mesh = 0; mesh < model.Meshes().size(); ++mesh )
        model.Draw( pass.Get(), mesh, 0 );
    wgpuRenderPassEncoderEnd( pass.Get() );
}

u64 GpuGrass::Prepare( WGPUCommandEncoder encoder,
                       vector<RenderView::GrassGround>& grounds,
                       const RenderScene& scene,
                       const Seen& seen,
                       GpuAssets& assets )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Grass" );
    mUsed = 0;
    if ( scene.mGrass.empty() or seen.mShare <= 0.0f )
    {
        grounds.clear();
        return 0;
    }
    u64 blades = 0;
    vector<RenderView::GrassGround> kept;
    for ( const RenderGrass& grass : scene.mGrass )
    {
        const auto modelMaybe = assets.TryModel( grass.mModel );
        if ( not modelMaybe or grass.mLook.mDensity <= 0.0f or grass.mLook.mHeight <= 0.0f or
             grass.mLook.mDistance <= 0.0f )
            continue;
        const u32 version = grass.mModel.Entry().Version();
        const auto had = ranges::find_if( grounds, [&]( const RenderView::GrassGround& ground ) {
            return ground.mHeights and ground.mEntity == grass.mEntity and ground.mModel == grass.mModel and
                   ground.mVersion == version and ground.mWorld == grass.mWorld;
        } );
        if ( had != grounds.end() )
            kept.push_back( std::move( *had ) );
        else
        {
            RenderView::GrassGround& made = kept.emplace_back();
            made.mEntity = grass.mEntity;
            made.mModel = grass.mModel;
            made.mVersion = version;
            made.mWorld = grass.mWorld;
            DrawGround( encoder, made, *modelMaybe, grass.mWorld );
        }
        const RenderView::GrassGround& ground = kept.back();

        const f32 far = grass.mLook.mDistance;
        const f32 near = min( cNear, far * 0.5f );
        const f32 across = max( ground.mSize.x, ground.mSize.z );
        const f32 tile = cTile * max( ceil( across / ( cTile * cMostTiles ) ), 1.0f );
        const f32 bladesOfTile = clamp( grass.mLook.mDensity * seen.mShare * tile * tile, 1.0f, cMostBladesOfTile );
        for ( vector<Chunk>& chunks : mChunkData )
            chunks.clear();
        const vec2 low( ground.mLow.x, ground.mLow.z );
        const vec2 high = low + vec2( ground.mSize.x, ground.mSize.z );
        const vec2 eye( seen.mEye.x, seen.mEye.z );
        const ivec2 first = ivec2( glm::floor( glm::max( low, eye - far ) / tile ) );
        const ivec2 last = ivec2( glm::floor( glm::min( high, eye + far ) / tile ) );
        const f32 bottom = ground.mLow.y;
        const f32 top = ground.mLow.y + ground.mSize.y;
        // What a blade may reach beside its tile, bent.
        const f32 reach = grass.mLook.mHeight * 1.5f;
        for ( i32 z = first.y; z <= last.y; ++z )
            for ( i32 x = first.x; x <= last.x; ++x )
            {
                const vec2 corner = vec2( x, z ) * tile;
                const vec3 from( corner.x, bottom, corner.y );
                const vec3 to( corner.x + tile, top, corner.y + tile );
                const f32 distance = glm::distance( seen.mEye, glm::clamp( seen.mEye, from, to ) );
                if ( distance >= far or not seen.mInView( from - reach, to + reach ) )
                    continue;
                // As many as the nearest corner has: farther in, the last of
                // them are shrunk to nothing.
                const f32 share = min( KeptAt( distance, near, far ) * 1.25f, 1.0f );
                const u32 count = static_cast<u32>( ceil( bladesOfTile * share ) );
                const size_t level = distance < cLevelEnds[0] ? 0 : distance < cLevelEnds[1] ? 1 : 2;
                for ( u32 blade = 0; blade < count; blade += cBladesOfChunk )
                    mChunkData[level].push_back(
                        Chunk{ .mCorner = corner, .mSeed = SeedOf( ivec2( x, z ) ), .mFirst = blade } );
            }
        mAllChunks.clear();
        if ( mUsed == mFields.size() )
            mFields.emplace_back();
        Field& field = mFields[mUsed];
        for ( size_t level = 0; level < mChunkData.size(); ++level )
        {
            mAllChunks.insert( mAllChunks.end(), mChunkData[level].begin(), mChunkData[level].end() );
            field.mEnds[level] = static_cast<u32>( mAllChunks.size() );
        }
        if ( mAllChunks.empty() )
            continue;
        ++mUsed;
        blades += mAllChunks.size() * cBladesOfChunk;

        const RenderWind wind = scene.mWindMaybe.value_or( RenderWind() );
        const Uniforms uniforms{ .mLow = ground.mLow,
                                 .mTile = tile,
                                 .mSize = ground.mSize,
                                 .mBlades = bladesOfTile,
                                 .mColor = vec3( ToLinear( grass.mLook.mColor ) ),
                                 .mHeight = grass.mLook.mHeight,
                                 .mRootColor = vec3( ToLinear( grass.mLook.mRootColor ) ),
                                 // Fewer blades hide as much of the ground.
                                 .mWidth = grass.mLook.mWidth / sqrt( min( seen.mShare, 1.0f ) ),
                                 .mWindWay = wind.mWay,
                                 .mWindTravel = wind.mTravel,
                                 .mWindStrength = wind.mStrength,
                                 .mGusts = wind.mGusts,
                                 .mGustSize = wind.mGustSize,
                                 .mTime = wind.mTime,
                                 .mNear = near,
                                 .mFar = far,
                                 .mVariation = clamp( grass.mLook.mVariation, 0.0f, 1.0f ),
                                 .mLeastUp = cos( grass.mLook.mMaxSlope ),
                                 .mPixel = seen.mPixel,
                                 .mPadding = {} };
        if ( not field.mUniforms )
            field.mUniforms = GpuBuffer( mGpu, WGPUBufferUsage_Uniform, sizeof( Uniforms ), "grass" );
        field.mUniforms.Write( mGpu, 0, AsBytes( uniforms ) );
        if ( const u64 bytes = mAllChunks.size() * sizeof( Chunk ); not field.mChunks or field.mChunks.Size() < bytes )
            field.mChunks = GpuBuffer( mGpu, WGPUBufferUsage_Storage, bytes * 2, "grass chunks" );
        field.mChunks.Write( mGpu, 0, AsBytes( mAllChunks ) );
        field.mGroup = CreateGroup( mGpu, "grass", mLayout.Get(),
                                    vector<WGPUBindGroupEntry>{ BufferBinding( 0, field.mUniforms ),
                                                                BufferBinding( 1, field.mChunks ),
                                                                TextureBinding( 2, ground.mHeights.View() ) } );
    }
    grounds = std::move( kept );
    return blades;
}

void GpuGrass::Draw( WGPURenderPassEncoder pass )
{
    if ( mUsed == 0 )
        return;
    wgpuRenderPassEncoderSetPipeline( pass, mPipeline.Get() );
    wgpuRenderPassEncoderSetIndexBuffer( pass, mIndices.Get(), WGPUIndexFormat_Uint32, 0, WGPU_WHOLE_SIZE );
    for ( const Field& field : span( mFields ).first( mUsed ) )
    {
        wgpuRenderPassEncoderSetBindGroup( pass, 2, field.mGroup.Get(), 0, nullptr );
        u32 firstIndex = 0;
        u32 firstChunk = 0;
        for ( u32 level = 0; level < field.mEnds.size(); ++level )
        {
            const u32 indices = TrianglesOf( level ) * 3 * cBladesOfChunk;
            if ( const u32 end = field.mEnds[level]; end > firstChunk )
            {
                wgpuRenderPassEncoderDrawIndexed( pass, indices, end - firstChunk, firstIndex, 0, firstChunk );
                firstChunk = end;
            }
            firstIndex += indices;
        }
    }
}
}
