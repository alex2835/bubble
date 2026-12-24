#include "bubble/render/gpu/gpu_pipeline.hpp"
#include "bubble/render/gpu/gpu.hpp"

namespace bubble
{
GpuShaderHandle CreateShader( const Gpu& gpu, string_view wgsl, string_view label )
{
    WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
    source.code = ToGpuString( wgsl );
    WGPUShaderModuleDescriptor descriptor = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
    descriptor.nextInChain = &source.chain;
    descriptor.label = ToGpuString( label );
    return GpuShaderHandle( wgpuDeviceCreateShaderModule( gpu.Device(), &descriptor ) );
}

GpuRenderPipelineHandle CreateRenderPipeline( const Gpu& gpu, const GpuPipelineOptions& options )
{
    GpuPipelineLayoutHandle layout;
    if ( not options.mBindGroupLayouts.empty() )
    {
        WGPUPipelineLayoutDescriptor layoutDescriptor = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
        layoutDescriptor.label = ToGpuString( options.mLabel );
        layoutDescriptor.bindGroupLayoutCount = options.mBindGroupLayouts.size();
        layoutDescriptor.bindGroupLayouts = options.mBindGroupLayouts.data();
        layout = GpuPipelineLayoutHandle( wgpuDeviceCreatePipelineLayout( gpu.Device(), &layoutDescriptor ) );
    }

    vector<WGPUVertexBufferLayout> buffers;
    buffers.reserve( options.mVertexBuffers.size() );
    for ( const GpuVertexBufferLayout& buffer : options.mVertexBuffers )
    {
        WGPUVertexBufferLayout bufferLayout = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
        bufferLayout.stepMode = WGPUVertexStepMode_Vertex;
        bufferLayout.arrayStride = buffer.mStride;
        bufferLayout.attributeCount = buffer.mAttributes.size();
        bufferLayout.attributes = buffer.mAttributes.data();
        buffers.push_back( bufferLayout );
    }

    WGPUBlendState blend = WGPU_BLEND_STATE_INIT;
    blend.color.srcFactor = options.mPremultiplied ? WGPUBlendFactor_One : WGPUBlendFactor_SrcAlpha;
    blend.color.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    blend.color.operation = WGPUBlendOperation_Add;
    blend.alpha.srcFactor = WGPUBlendFactor_One;
    blend.alpha.dstFactor = WGPUBlendFactor_OneMinusSrcAlpha;
    blend.alpha.operation = WGPUBlendOperation_Add;
    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = options.mColorFormat;
    target.blend = options.mBlend ? &blend : nullptr;
    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = options.mShader;
    fragment.entryPoint = ToGpuString( options.mFragmentEntry );
    fragment.targetCount = options.mColorFormat == WGPUTextureFormat_Undefined ? 0 : 1;
    fragment.targets = &target;

    WGPUDepthStencilState depth = WGPU_DEPTH_STENCIL_STATE_INIT;
    if ( options.mDepth )
    {
        depth.format = options.mDepth->mFormat;
        depth.depthWriteEnabled = options.mDepth->mWrite ? WGPUOptionalBool_True : WGPUOptionalBool_False;
        depth.depthCompare = options.mDepth->mCompare;
        depth.depthBias = options.mDepth->mBias;
        depth.depthBiasSlopeScale = options.mDepth->mBiasSlopeScale;
    }

    WGPURenderPipelineDescriptor descriptor = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    descriptor.label = ToGpuString( options.mLabel );
    descriptor.layout = layout.Get();
    descriptor.vertex.module = options.mShader;
    descriptor.vertex.entryPoint = ToGpuString( options.mVertexEntry );
    descriptor.vertex.bufferCount = buffers.size();
    descriptor.vertex.buffers = buffers.data();
    descriptor.primitive.topology = options.mTopology;
    descriptor.primitive.frontFace = WGPUFrontFace_CCW;
    descriptor.primitive.cullMode = options.mCullMode;
    descriptor.multisample.count = options.mSamples;
    descriptor.multisample.alphaToCoverageEnabled = options.mAlphaToCoverage;
    descriptor.depthStencil = options.mDepth ? &depth : nullptr;
    descriptor.fragment = options.mFragmentEntry.empty() ? nullptr : &fragment;
    // The pipeline keeps its layout; ours goes when this returns.
    return GpuRenderPipelineHandle( wgpuDeviceCreateRenderPipeline( gpu.Device(), &descriptor ) );
}

GpuComputePipelineHandle CreateComputePipeline( const Gpu& gpu,
                                                string_view label,
                                                WGPUShaderModule shader,
                                                string_view entry,
                                                const vector<WGPUBindGroupLayout>& groups )
{
    WGPUPipelineLayoutDescriptor layoutDescriptor = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
    layoutDescriptor.label = ToGpuString( label );
    layoutDescriptor.bindGroupLayoutCount = groups.size();
    layoutDescriptor.bindGroupLayouts = groups.data();
    const GpuPipelineLayoutHandle layout( wgpuDeviceCreatePipelineLayout( gpu.Device(), &layoutDescriptor ) );
    WGPUComputePipelineDescriptor descriptor = WGPU_COMPUTE_PIPELINE_DESCRIPTOR_INIT;
    descriptor.label = ToGpuString( label );
    descriptor.layout = layout.Get();
    descriptor.compute.module = shader;
    descriptor.compute.entryPoint = ToGpuString( entry );
    return GpuComputePipelineHandle( wgpuDeviceCreateComputePipeline( gpu.Device(), &descriptor ) );
}
}
