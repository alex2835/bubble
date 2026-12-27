#include "gpu_water.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/gpu_binding.hpp"
#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/gpu/shaders.hpp"
#include "bubble/render/water.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "gpu_materials.hpp"

namespace bubble
{
// water.wgsl's WaterField.
struct GpuWater::Field
{
    mat4 mToWorld{ 1.0f };
    vec3 mColor{ 0.0f };
    f32 mClarity = 1;
    vec2 mHalfSize{ 1.0f };
    f32 mWaves = 0;
    f32 mWaveSize = 1;
    f32 mFoam = 0;
    array<f32, 3> mPadding{};
};

// water.wgsl's WaterRing.
struct GpuWater::Ring
{
    vec3 mPlace{ 0.0f };
    f32 mAge = 0;
    f32 mStrength = 0;
    array<f32, 3> mPadding{};
};

// water_behind.wgsl's BehindView.
struct GpuWater::CopyUniforms
{
    vec2 mDepth{ 0.0f };
    i32 mSamples = 1;
    i32 mColor = 1;
};

GpuWater::GpuWater( Gpu& gpu,
                    WGPUBindGroupLayout frame,
                    WGPUBindGroupLayout objects,
                    WGPUBindGroupLayout skyLight,
                    u32 samples )
    : mGpu( gpu ),
      mSamples( samples )
{
    static_assert( sizeof( Field ) == 112 );
    static_assert( offsetof( Field, mHalfSize ) == 80 );
    static_assert( sizeof( CopyUniforms ) == 16 );
    mShader = CreateShader( gpu,
                            format( "{}\n{}\n{}\n{}", EngineShader( "lit.wgsl" ), EngineShader( "fog.wgsl" ),
                                    EngineShader( "wind.wgsl" ), EngineShader( "water.wgsl" ) ),
                            "water.wgsl" );
    const bool several = samples > 1;
    mCopyShader = CreateShader(
        gpu,
        format( "alias Drawn = {}<f32>; alias Depths = {};\n{}", several ? "texture_multisampled_2d" : "texture_2d",
                several ? "texture_depth_multisampled_2d" : "texture_depth_2d", EngineShader( "water_behind.wgsl" ) ),
        "water_behind.wgsl" );
    mLayout = CreateLayout(
        gpu, "water",
        vector<WGPUBindGroupLayoutEntry>{
            BufferEntry( 0, WGPUShaderStage_Vertex | WGPUShaderStage_Fragment, WGPUBufferBindingType_ReadOnlyStorage ),
            TextureEntry( 1, WGPUTextureSampleType_Float ), SamplerEntry( 2, WGPUSamplerBindingType_Filtering ),
            BufferEntry( 3, WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform ) } );
    WGPUBindGroupLayoutEntry drawn = TextureEntry( 1, WGPUTextureSampleType_UnfilterableFloat );
    drawn.texture.multisampled = several;
    WGPUBindGroupLayoutEntry depths = TextureEntry( 2, WGPUTextureSampleType_Depth );
    depths.texture.multisampled = several;
    mCopyLayout =
        CreateLayout( gpu, "behind water",
                      vector<WGPUBindGroupLayoutEntry>{
                          BufferEntry( 0, WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform ), drawn, depths } );
    // Behind what is nearer, writing no depth: it is looked at.
    GpuPipelineOptions options{ .mLabel = "water",
                                .mShader = mShader.Get(),
                                .mVertexEntry = "vs_water",
                                .mFragmentEntry = "fs_water",
                                .mBindGroupLayouts = { frame, objects, mLayout.Get(), skyLight },
                                .mVertexBuffers = {},
                                .mColorFormat = cHdrFormat,
                                .mDepth = GpuDepthOptions{ .mFormat = cDepthFormat,
                                                           .mCompare = WGPUCompareFunction_Greater,
                                                           .mWrite = false,
                                                           .mBias = 0,
                                                           .mBiasSlopeScale = 0 },
                                .mTopology = WGPUPrimitiveTopology_TriangleList,
                                .mCullMode = WGPUCullMode_None,
                                .mBlend = true,
                                .mSamples = samples };
    mPipeline = CreateRenderPipeline( gpu, options );
    options.mLabel = "in water";
    options.mVertexEntry = "vs_water_veil";
    options.mFragmentEntry = "fs_water_veil";
    options.mDepth->mCompare = WGPUCompareFunction_Always;
    mVeilPipeline = CreateRenderPipeline( gpu, options );
    mCopyPipeline = CreateRenderPipeline( gpu, GpuPipelineOptions{ .mLabel = "behind water",
                                                                   .mShader = mCopyShader.Get(),
                                                                   .mVertexEntry = "vs_main",
                                                                   .mFragmentEntry = "fs_main",
                                                                   .mBindGroupLayouts = { mCopyLayout.Get() },
                                                                   .mVertexBuffers = {},
                                                                   .mColorFormat = cHdrFormat,
                                                                   .mDepth = nullopt,
                                                                   .mTopology = WGPUPrimitiveTopology_TriangleList,
                                                                   .mCullMode = WGPUCullMode_None,
                                                                   .mBlend = false } );
    WGPUSamplerDescriptor sampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sampler.label = ToGpuString( "water" );
    sampler.magFilter = WGPUFilterMode_Linear;
    sampler.minFilter = WGPUFilterMode_Linear;
    mSampler = GpuSamplerHandle( wgpuDeviceCreateSampler( gpu.Device(), &sampler ) );
    mCopyUniforms = GpuBuffer( gpu, WGPUBufferUsage_Uniform, sizeof( CopyUniforms ), "behind water" );
}

GpuWater::~GpuWater() = default;

u32 GpuWater::Prepare( const RenderScene& scene, vec3 eye, f32 near, const function<bool( vec3, vec3 )>& inView )
{
    mData.clear();
    vector<pair<f32, u32>> order;
    for ( u32 at = 0; at < scene.mWaters.size(); ++at )
    {
        const RenderWater& water = scene.mWaters[at];
        vec3 low( water.mWorld[3] );
        vec3 high = low;
        for ( const vec2 corner : { vec2( -1, -1 ), vec2( 1, -1 ), vec2( -1, 1 ), vec2( 1, 1 ) } )
        {
            const vec2 place = corner * water.mSize * 0.5f;
            const vec3 there( water.mWorld * vec4( place.x, 0.0f, place.y, 1.0f ) );
            low = glm::min( low, there );
            high = glm::max( high, there );
        }
        if ( not inView( low, high ) )
            continue;
        const vec3 nearest = glm::clamp( eye, low, high ) - eye;
        order.emplace_back( glm::dot( nearest, nearest ), at );
    }
    // The lowest surface over the eye, within its edges - or just under it:
    // the picture begins at the near plane, a part of which may be in it.
    mUnder = false;
    u32 under = 0;
    f32 over = 0;
    for ( u32 at = 0; at < scene.mWaters.size(); ++at )
    {
        const RenderWater& water = scene.mWaters[at];
        const vec3 up = glm::cross( vec3( water.mWorld[2] ), vec3( water.mWorld[0] ) );
        if ( abs( glm::determinant( water.mWorld ) ) < 1e-9f or up.y <= 0.0f )
            continue;
        const vec3 place( glm::inverse( water.mWorld ) * vec4( eye, 1.0f ) );
        const f32 depth = glm::dot( vec3( water.mWorld[3] ) - eye, glm::normalize( up ) );
        if ( depth <= -2.0f * near or abs( place.x ) > water.mSize.x * 0.5f or abs( place.z ) > water.mSize.y * 0.5f or
             ( mUnder and depth >= over ) )
            continue;
        mUnder = true;
        under = at;
        over = depth;
    }
    mInView = static_cast<u32>( order.size() );
    if ( order.empty() and not mUnder )
        return 0;
    // From the farthest: one is seen through another.
    ranges::sort( order, []( const auto& a, const auto& b ) { return a.first > b.first; } );
    const auto add = [&]( const RenderWater& water ) {
        mData.push_back( Field{ .mToWorld = water.mWorld,
                                .mColor = water.mColor,
                                .mClarity = water.mClarity,
                                .mHalfSize = water.mSize * 0.5f,
                                .mWaves = water.mWaves,
                                .mWaveSize = water.mWaveSize,
                                .mFoam = water.mFoam } );
    };
    for ( const auto& [_, at] : order )
        add( scene.mWaters[at] );
    if ( mUnder )
        add( scene.mWaters[under] );
    const u64 size = mData.size() * sizeof( Field );
    if ( not mFields or mFields.Size() < size )
        mFields = GpuBuffer( mGpu, WGPUBufferUsage_Storage, size, "water" );
    mFields.Write( mGpu, 0, AsBytes( mData ) );
    // Those of no strength end them.
    static_assert( sizeof( Ring ) == 32 and WaterRings::cMost == 32 );
    array<Ring, WaterRings::cMost> rings{};
    for ( size_t at = 0; at < min( rings.size(), scene.mWaterRings.size() ); ++at )
        rings[at] = Ring{ .mPlace = scene.mWaterRings[at].mPlace,
                          .mAge = scene.mWaterRings[at].mAge,
                          .mStrength = scene.mWaterRings[at].mStrength };
    if ( not mRings )
        mRings = GpuBuffer( mGpu, WGPUBufferUsage_Uniform, sizeof( rings ), "water rings" );
    mRings.Write( mGpu, 0, AsBytes( rings ) );
    return mInView;
}

void GpuWater::Copy( WGPUCommandEncoder encoder,
                     RenderView::Water& water,
                     const GpuTexture& drawn,
                     const GpuTexture& depth,
                     const mat4& projection,
                     bool picture )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Water: behind" );
    if ( not water.mBehind or water.mBehind.Size() != drawn.Size() )
        water.mBehind = GpuTexture(
            mGpu, GpuTextureOptions{ .mSize = drawn.Size(),
                                     .mMips = 1,
                                     .mFormat = cHdrFormat,
                                     .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                     .mLabel = "behind water" } );
    mCopyUniforms.Write( mGpu, 0,
                         AsBytes( CopyUniforms{ .mDepth = vec2( projection[2][2], projection[3][2] ),
                                                .mSamples = static_cast<i32>( mSamples ),
                                                .mColor = picture ? 1 : 0 } ) );
    const GpuBindGroupHandle group =
        CreateGroup( mGpu, "behind water", mCopyLayout.Get(),
                     vector<WGPUBindGroupEntry>{ BufferBinding( 0, mCopyUniforms ), TextureBinding( 1, drawn.View() ),
                                                 TextureBinding( 2, depth.View() ) } );
    WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    color.view = water.mBehind.View();
    color.loadOp = WGPULoadOp_Clear;
    color.storeOp = WGPUStoreOp_Store;
    WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
    descriptor.label = ToGpuString( "behind water" );
    descriptor.colorAttachmentCount = 1;
    descriptor.colorAttachments = &color;
    descriptor.timestampWrites = mGpu.TimePass( "behind water" );
    const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder, &descriptor ) );
    wgpuRenderPassEncoderSetPipeline( pass.Get(), mCopyPipeline.Get() );
    wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, group.Get(), 0, nullptr );
    wgpuRenderPassEncoderDraw( pass.Get(), 3, 1, 0, 0 );
    wgpuRenderPassEncoderEnd( pass.Get() );
}

void GpuWater::Draw( WGPURenderPassEncoder pass, const RenderView::Water& water )
{
    const GpuBindGroupHandle group =
        CreateGroup( mGpu, "water", mLayout.Get(),
                     vector<WGPUBindGroupEntry>{ BufferBinding( 0, mFields ), TextureBinding( 1, water.mBehind.View() ),
                                                 SamplerBinding( 2, mSampler.Get() ), BufferBinding( 3, mRings ) } );
    wgpuRenderPassEncoderSetPipeline( pass, mPipeline.Get() );
    wgpuRenderPassEncoderSetBindGroup( pass, 2, group.Get(), 0, nullptr );
    if ( mInView > 0 )
        wgpuRenderPassEncoderDraw( pass, 6, mInView, 0, 0 );
    if ( not mUnder )
        return;
    wgpuRenderPassEncoderSetPipeline( pass, mVeilPipeline.Get() );
    wgpuRenderPassEncoderDraw( pass, 3, 1, 0, mInView );
}
}
