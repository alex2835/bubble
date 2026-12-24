#include "gpu_particles.hpp"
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
// particles.wgsl's Particle.
struct GpuParticles::Data
{
    RenderParticle mParticle;
    f32 mGlow = 0;
    f32 mLit = 0;
    f32 mSpot = 0;
    array<f32, 7> mPadding{};
};

GpuParticles::GpuParticles( Gpu& gpu,
                            WGPUBindGroupLayout frame,
                            WGPUBindGroupLayout objects,
                            WGPUBindGroupLayout skyLight,
                            u32 samples )
    : mGpu( gpu )
{
    static_assert( sizeof( RenderParticle ) == 104 );
    static_assert( offsetof( RenderParticle, mColor ) == 16 );
    static_assert( offsetof( RenderParticle, mStretch ) == 32 );
    static_assert( offsetof( RenderParticle, mUv ) == 48 );
    static_assert( offsetof( RenderParticle, mUp ) == 80 );
    static_assert( offsetof( RenderParticle, mNextUv ) == 96 );
    static_assert( sizeof( Data ) == 144 );
    mShader = CreateShader( gpu,
                            format( "{}\n{}\n{}\n{}", EngineShader( "lit.wgsl" ), EngineShader( "fog.wgsl" ),
                                    EngineShader( "wind.wgsl" ), EngineShader( "particles.wgsl" ) ),
                            "particles.wgsl" );
    mLayout = CreateLayout( gpu, "particles",
                            vector<WGPUBindGroupLayoutEntry>{
                                BufferEntry( 0, WGPUShaderStage_Vertex, WGPUBufferBindingType_ReadOnlyStorage ),
                                TextureEntry( 1, WGPUTextureSampleType_Float ),
                                SamplerEntry( 2, WGPUSamplerBindingType_Filtering ),
                                TextureEntry( 3, WGPUTextureSampleType_Float ) } );
    // Behind what is nearer, hiding nothing itself.
    mPipeline = CreateRenderPipeline(
        gpu, GpuPipelineOptions{ .mLabel = "particles",
                                 .mShader = mShader.Get(),
                                 .mVertexEntry = "vs_particle",
                                 .mFragmentEntry = "fs_particle",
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
                                 .mPremultiplied = true,
                                 .mSamples = samples } );
    WGPUSamplerDescriptor sampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sampler.label = ToGpuString( "particles" );
    sampler.magFilter = WGPUFilterMode_Linear;
    sampler.minFilter = WGPUFilterMode_Linear;
    sampler.mipmapFilter = WGPUMipmapFilterMode_Linear;
    mSampler = GpuSamplerHandle( wgpuDeviceCreateSampler( gpu.Device(), &sampler ) );
    mWhite = GpuTexture( gpu, GpuTextureOptions{ .mSize = ivec2( 1 ), .mMips = 1, .mLabel = "particle spot" } );
    mWhite.Write( gpu, 0, AsBytes( array<u8, 4>{ 255, 255, 255, 255 } ) );
}

GpuParticles::~GpuParticles() = default;

void GpuParticles::Prepare( const RenderScene& scene,
                            vec3 eye,
                            const function<bool( vec3, vec3 )>& inView,
                            GpuAssets& assets )
{
    BUBBLE_PROFILE_ZONE();
    mData.clear();
    mBatches.clear();
    mOrder.clear();
    mSoft = false;
    const auto away = [&]( vec3 point ) { return glm::dot( point - eye, point - eye ); };
    for ( u32 at = 0; at < scene.mParticleGroups.size(); ++at )
        if ( const RenderParticleGroup& group = scene.mParticleGroups[at]; inView( group.mMin, group.mMax ) )
            mOrder.emplace_back( away( ( group.mMin + group.mMax ) * 0.5f ), at );
    ranges::sort( mOrder, ranges::greater{} );
    for ( const auto& [distance, at] : mOrder )
    {
        const RenderParticleGroup& group = scene.mParticleGroups[at];
        WGPUTextureView texture = mWhite.View();
        if ( group.mTexture )
        {
            const auto textureMaybe = assets.TryTexture( group.mTexture );
            // Not come yet: nothing, rather than spots for a moment.
            if ( not textureMaybe )
                continue;
            texture = textureMaybe->View();
        }
        if ( mBatches.empty() or mBatches.back().mTexture != texture )
            mBatches.push_back( Batch{ .mFirst = static_cast<u32>( mData.size() ), .mCount = 0, .mTexture = texture } );
        mWithin.clear();
        for ( u32 i = group.mFirst; i < group.mFirst + group.mCount; ++i )
            mWithin.emplace_back( away( scene.mParticles[i].mPosition ), i );
        // Light adds up the same in any order.
        if ( not group.mGlow )
            ranges::sort( mWithin, ranges::greater{} );
        for ( const auto& [apart, i] : mWithin )
            mData.push_back( Data{ .mParticle = scene.mParticles[i],
                                   .mGlow = group.mGlow ? 1.0f : 0.0f,
                                   .mLit = group.mLit ? 1.0f : 0.0f,
                                   .mSpot = group.mTexture ? 0.0f : 1.0f } );
        mSoft = mSoft or ( group.mCount > 0 and scene.mParticles[group.mFirst].mSoftness > 0.0f );
        mBatches.back().mCount += group.mCount;
    }
    if ( mData.empty() )
        return;
    if ( const u64 bytes = mData.size() * sizeof( Data ); not mBuffer or mBuffer.Size() < bytes )
        mBuffer = GpuBuffer( mGpu, WGPUBufferUsage_Storage, bytes * 2, "particles" );
    mBuffer.Write( mGpu, 0, AsBytes( mData ) );
}

void GpuParticles::Draw( WGPURenderPassEncoder pass, WGPUTextureView behind )
{
    if ( mBatches.empty() )
        return;
    mGroups.clear();
    for ( const Batch& batch : mBatches )
        if ( not mGroups.contains( batch.mTexture ) )
            mGroups.emplace( batch.mTexture,
                             CreateGroup( mGpu, "particles", mLayout.Get(),
                                          vector<WGPUBindGroupEntry>{
                                              BufferBinding( 0, mBuffer ), TextureBinding( 1, batch.mTexture ),
                                              SamplerBinding( 2, mSampler.Get() ),
                                              TextureBinding( 3, behind ? behind : mWhite.View() ) } ) );
    wgpuRenderPassEncoderSetPipeline( pass, mPipeline.Get() );
    for ( const Batch& batch : mBatches )
    {
        wgpuRenderPassEncoderSetBindGroup( pass, 2, mGroups.at( batch.mTexture ).Get(), 0, nullptr );
        wgpuRenderPassEncoderDraw( pass, 6, batch.mCount, 0, batch.mFirst );
    }
}
}
