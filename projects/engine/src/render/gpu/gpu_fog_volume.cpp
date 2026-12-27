#include "gpu_fog_volume.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/gpu_binding.hpp"
#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/gpu/shaders.hpp"
#include "bubble/types/format.hpp"
#include "gpu_materials.hpp"

namespace bubble
{
struct GpuFogVolume::Uniforms
{
    mat4 mScreenToDirection{ 1.0f };
    f32 mLampGlow = 0;
    array<f32, 3> mPadding{};
};

namespace
{
constexpr ivec2 cColumns{ 160, 90 };
constexpr u32 cSlices = 64;
// fog_volume.wgsl's workgroup, each way.
constexpr i32 cGroup = 8;

GpuTexture MakeVolume( const Gpu& gpu, ivec2 columns, u32 slices, string_view label )
{
    return GpuTexture( gpu,
                       GpuTextureOptions{ .mSize = columns,
                                          .mMips = 1,
                                          .mFormat = cHdrFormat,
                                          .mUsage = WGPUTextureUsage_StorageBinding | WGPUTextureUsage_TextureBinding,
                                          .mSlices = slices,
                                          .mLabel = label } );
}
}

GpuFogVolume::GpuFogVolume( Gpu& gpu, WGPUBindGroupLayout frame, WGPUBindGroupLayout objects ) : mGpu( gpu )
{
    static_assert( sizeof( Uniforms ) == 80 );
    mShader = CreateShader( gpu,
                            format( "{}\n{}\n{}\n{}", EngineShader( "lit.wgsl" ), EngineShader( "fog.wgsl" ),
                                    EngineShader( "wind.wgsl" ), EngineShader( "fog_volume.wgsl" ) ),
                            "fog_volume.wgsl" );
    WGPUBindGroupLayoutEntry air = WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    air.binding = 1;
    air.visibility = WGPUShaderStage_Compute;
    air.storageTexture.access = WGPUStorageTextureAccess_WriteOnly;
    air.storageTexture.format = cHdrFormat;
    air.storageTexture.viewDimension = WGPUTextureViewDimension_3D;
    mLayout = CreateLayout( gpu, "fog volume",
                            vector<WGPUBindGroupLayoutEntry>{
                                BufferEntry( 0, WGPUShaderStage_Compute, WGPUBufferBindingType_Uniform ), air } );
    mPipeline = CreateComputePipeline( gpu, "fog volume", mShader.Get(), "cs_main",
                                       vector<WGPUBindGroupLayout>{ frame, objects, mLayout.Get() } );
    WGPUSamplerDescriptor sampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sampler.label = ToGpuString( "fog volume" );
    sampler.magFilter = WGPUFilterMode_Linear;
    sampler.minFilter = WGPUFilterMode_Linear;
    mSampler = GpuSamplerHandle( wgpuDeviceCreateSampler( gpu.Device(), &sampler ) );
    mUniforms = GpuBuffer( gpu, WGPUBufferUsage_Uniform, sizeof( Uniforms ), "fog volume" );
    mNone = MakeVolume( gpu, ivec2( 1 ), 1, "no fog volume" );
}

bool GpuFogVolume::Fit( bool on )
{
    if ( not on or mAir )
        return false;
    mAir = MakeVolume( mGpu, cColumns, cSlices, "fog volume" );
    mGroup =
        CreateGroup( mGpu, "fog volume", mLayout.Get(),
                     vector<WGPUBindGroupEntry>{ BufferBinding( 0, mUniforms ), TextureBinding( 1, mAir.View() ) } );
    return true;
}

void GpuFogVolume::Draw( WGPUCommandEncoder encoder,
                         WGPUBindGroup frame,
                         WGPUBindGroup objects,
                         const mat4& screenToDirection,
                         f32 lampGlow )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Fog volume" );
    mUniforms.Write(
        mGpu, 0,
        AsBytes( Uniforms{ .mScreenToDirection = screenToDirection, .mLampGlow = lampGlow, .mPadding = {} } ) );
    WGPUComputePassDescriptor descriptor = WGPU_COMPUTE_PASS_DESCRIPTOR_INIT;
    descriptor.label = ToGpuString( "fog volume" );
    descriptor.timestampWrites = mGpu.TimePass( "fog volume" );
    const GpuComputePassHandle pass( wgpuCommandEncoderBeginComputePass( encoder, &descriptor ) );
    wgpuComputePassEncoderSetPipeline( pass.Get(), mPipeline.Get() );
    wgpuComputePassEncoderSetBindGroup( pass.Get(), 0, frame, 0, nullptr );
    wgpuComputePassEncoderSetBindGroup( pass.Get(), 1, objects, 0, nullptr );
    wgpuComputePassEncoderSetBindGroup( pass.Get(), 2, mGroup.Get(), 0, nullptr );
    wgpuComputePassEncoderDispatchWorkgroups( pass.Get(), static_cast<u32>( ( cColumns.x + cGroup - 1 ) / cGroup ),
                                              static_cast<u32>( ( cColumns.y + cGroup - 1 ) / cGroup ), 1 );
    wgpuComputePassEncoderEnd( pass.Get() );
}
}
