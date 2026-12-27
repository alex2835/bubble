#include "gpu_impostors.hpp"
#include "bubble/assets/model_asset.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/render/gpu/gpu_binding.hpp"
#include "bubble/render/gpu/shaders.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include <glm/packing.hpp>

namespace bubble
{
namespace
{
// As impostor.wgsl has them: around the model, and the heights they are taken
// from - from the side, halfway and nearly over it.
constexpr u32 cSides = 8;
constexpr array<f32, 3> cHeights{ glm::radians( 5.0f ), glm::radians( 40.0f ), glm::radians( 75.0f ) };
constexpr u32 cPictures = cSides * static_cast<u32>( cHeights.size() );
// Texels along the longer side of a picture from the side; those from above
// have half of that.
constexpr f32 cTexels = 256.0f;
// Texels about it with nothing in them, so that a smaller level never has
// the picture beside.
constexpr f32 cMargin = 8.0f;
constexpr u32 cLevels = 4;
// Drawn this many times larger and shrunk: a leaf is thinner than a texel.
constexpr u32 cLarger = 4;
// Frames nobody asks for one before it goes.
constexpr u64 cKept = 600;
constexpr u64 cUniformStride = 256;

// lit.wgsl's Object.
struct ObjectData
{
    mat4 mModel{ 1.0f };
    mat4 mNormal{ 1.0f };
    vec4 mTint{ 1.0f };
    u32 mEntity = 0;
    u32 mSkin = 0;
    u32 mDecal = 0;
    u32 mBends = 0;
};
static_assert( sizeof( ObjectData ) == 160 );

struct ShrinkData
{
    uvec2 mCorner{ 0u };
    u32 mBy = 1;
    u32 mPadding = 0;
};

vec3 TowardOf( f32 around, f32 height )
{
    return vec3( sin( around ) * cos( height ), sin( height ), cos( around ) * cos( height ) );
}

vec3 RightOf( f32 around )
{
    return vec3( cos( around ), 0.0f, -sin( around ) );
}

ModelAsset RectangleModel()
{
    ModelMesh mesh;
    for ( const vec2 corner : { vec2( -1.0f, -1.0f ), vec2( 1.0f, -1.0f ), vec2( 1.0f, 1.0f ), vec2( -1.0f, 1.0f ) } )
        mesh.mVertices.push_back( ModelVertex{ .mPosition = vec3( corner, 0.0f ),
                                               .mNormal = vec3( 0.0f, 0.0f, 1.0f ),
                                               .mUv = vec2( corner.x, -corner.y ) * 0.5f + 0.5f } );
    mesh.mLods.push_back( ModelLod{ .mError = 0, .mIndices = { 0, 1, 2, 0, 2, 3 } } );
    ModelAsset model;
    model.mMin = vec3( -1.0f, -1.0f, 0.0f );
    model.mMax = vec3( 1.0f, 1.0f, 0.0f );
    model.mMeshes.push_back( std::move( mesh ) );
    return model;
}

WGPURenderPassColorAttachment Onto( WGPUTextureView view, bool clear )
{
    WGPURenderPassColorAttachment color = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
    color.view = view;
    color.loadOp = clear ? WGPULoadOp_Clear : WGPULoadOp_Load;
    color.storeOp = WGPUStoreOp_Store;
    color.clearValue = WGPUColor{ 0.0, 0.0, 0.0, 0.0 };
    return color;
}
}

ImpostorPictures PicturesFrom( vec3 toward )
{
    const f32 up = asin( glm::clamp( toward.y, -1.0f, 1.0f ) );
    u32 height = 0;
    while ( height + 1 < cHeights.size() and up > ( cHeights[height] + cHeights[height + 1] ) * 0.5f )
        ++height;
    const f32 turns = atan2( toward.x, toward.z ) / glm::two_pi<f32>();
    const f32 side = ( turns < 0.0f ? turns + 1.0f : turns ) * static_cast<f32>( cSides );
    const u32 before = static_cast<u32>( side );
    // Mostly one of them: two at once are blurred.
    return ImpostorPictures{ .mFirst = height * cSides + before % cSides,
                             .mSecond = height * cSides + ( before + 1 ) % cSides,
                             .mShare = glm::smoothstep( 0.3f, 0.7f, side - static_cast<f32>( before ) ) };
}

pair<vec3, vec3> RectangleFrom( vec3 toward )
{
    const vec3 right = RightOf( atan2( toward.x, toward.z ) );
    return pair<vec3, vec3>( right, glm::cross( toward, right ) );
}

GpuImpostors::GpuImpostors( Gpu& gpu,
                            GpuMaterials& materials,
                            WGPUBindGroupLayout frame,
                            WGPUBindGroupLayout objects,
                            WGPUBindGroupLayout skyLight,
                            WGPUBindGroupLayout shadowFrame,
                            u32 samples )
    : mGpu( gpu ),
      mMaterials( materials ),
      mRectangle( gpu, RectangleModel(), "impostor" ),
      mSceneObjects( objects )
{
    mShader = CreateShader( gpu,
                            format( "{}\n{}\n{}\n{}", EngineShader( "lit.wgsl" ), EngineShader( "fog.wgsl" ),
                                    EngineShader( "wind.wgsl" ), EngineShader( "impostor.wgsl" ) ),
                            "impostor.wgsl" );
    mShrink = CreateShader( gpu, EngineShader( "impostor_shrink.wgsl" ), "impostor_shrink.wgsl" );
    mLayout = CreateLayout( gpu, "impostor",
                            vector<WGPUBindGroupLayoutEntry>{ TextureEntry( 0, WGPUTextureSampleType_Float ),
                                                              TextureEntry( 1, WGPUTextureSampleType_Float ),
                                                              TextureEntry( 2, WGPUTextureSampleType_Float ),
                                                              SamplerEntry( 3, WGPUSamplerBindingType_Filtering ) } );
    WGPUBindGroupLayoutEntry shrink = BufferEntry( 0, WGPUShaderStage_Fragment, WGPUBufferBindingType_Uniform );
    shrink.buffer.hasDynamicOffset = true;
    shrink.buffer.minBindingSize = sizeof( ShrinkData );
    mShrinkLayout = CreateLayout(
        gpu, "impostor made smaller",
        vector<WGPUBindGroupLayoutEntry>{ shrink, TextureEntry( 1, WGPUTextureSampleType_UnfilterableFloat ) } );

    GpuPipelineOptions options;
    options.mLabel = "impostor";
    options.mShader = mShader.Get();
    options.mVertexEntry = "vs_impostor";
    options.mFragmentEntry = "fs_impostor";
    options.mBindGroupLayouts = { frame, objects, mLayout.Get(), skyLight };
    options.mVertexBuffers = { ModelVertexLayout() };
    options.mColorFormat = cHdrFormat;
    options.mDepth = GpuDepthOptions{ .mFormat = cDepthFormat };
    options.mCullMode = WGPUCullMode_None;
    options.mAlphaToCoverage = samples > 1;
    options.mSamples = samples;
    mPipeline = CreateRenderPipeline( gpu, options );
    options.mFragmentEntry = "fs_impostor_depth";
    options.mBindGroupLayouts = { shadowFrame, objects, mLayout.Get() };
    options.mColorFormat = WGPUTextureFormat_Undefined;
    options.mAlphaToCoverage = false;
    options.mSamples = 1;
    mDepthPipeline = CreateRenderPipeline( gpu, options );
    options.mDepth = cShadowDepth;
    mShadowPipeline = CreateRenderPipeline( gpu, options );

    for ( size_t kind = 0; kind < cImpostorFormats.size(); ++kind )
    {
        GpuPipelineOptions smaller;
        smaller.mLabel = "impostor made smaller";
        smaller.mShader = mShrink.Get();
        smaller.mBindGroupLayouts = { mShrinkLayout.Get() };
        smaller.mColorFormat = cImpostorFormats[kind];
        smaller.mCullMode = WGPUCullMode_None;
        mShrinkPipelines[kind] = CreateRenderPipeline( gpu, smaller );
    }

    WGPUSamplerDescriptor sampler = WGPU_SAMPLER_DESCRIPTOR_INIT;
    sampler.label = ToGpuString( "impostor" );
    sampler.magFilter = WGPUFilterMode_Linear;
    sampler.minFilter = WGPUFilterMode_Linear;
    sampler.mipmapFilter = WGPUMipmapFilterMode_Linear;
    mSampler = GpuSamplerHandle( wgpuDeviceCreateSampler( gpu.Device(), &sampler ) );
}

GpuImpostors::~GpuImpostors() = default;

void GpuImpostors::BeginFrame()
{
    ++mFrame;
    mTook = false;
    mWaiting = false;
    erase_if( mEntries, [&]( const Scope<Entry>& entry ) { return entry->mAsked + cKept < mFrame; } );
}

OptRef<const GpuImpostor> GpuImpostors::TryFor( const AssetRef<ModelAsset>& modelRef,
                                                const GpuModel& model,
                                                const vector<AssetRef<MaterialAsset>>& materials,
                                                const function<WGPUBindGroup( const mat4&, vec3 )>& frameFor )
{
    const auto assetMaybe = modelRef.TryGet();
    u32 triangles = 0;
    for ( const GpuMesh& mesh : model.Meshes() )
        triangles += mesh.mLods.front().mIndexCount / 3;
    if ( not assetMaybe or not model.RestSkin().empty() or triangles < cWorth )
        return nullopt;

    const AssetRef<MaterialAsset> none;
    const auto materialOf = [&]( size_t mesh ) -> const AssetRef<MaterialAsset>& {
        return mesh < materials.size() ? materials[mesh] : none;
    };
    vector<AssetId> ids;
    vector<u32> seen{ modelRef.Entry().Version() };
    vector<Part> parts;
    for ( size_t mesh = 0; mesh < model.Meshes().size(); ++mesh )
    {
        const auto materialMaybe = mMaterials.TryFor( materialOf( mesh ) );
        if ( not materialMaybe )
        {
            mWaiting = true;
            return nullopt;
        }
        ids.push_back( materialOf( mesh ) ? materialOf( mesh ).Entry().Id() : AssetId() );
        seen.push_back( materialMaybe->mGeneration );
        parts.push_back( Part{ .mMaterial = *materialMaybe, .mPipelines = {} } );
    }
    const AssetId id = modelRef.Entry().Id();
    auto found = ranges::find_if(
        mEntries, [&]( const Scope<Entry>& entry ) { return entry->mModel == id and entry->mMaterials == ids; } );
    if ( found == mEntries.end() )
    {
        mEntries.push_back( CreateScope<Entry>() );
        found = mEntries.end() - 1;
        ( *found )->mModel = id;
        ( *found )->mMaterials = std::move( ids );
    }
    Entry& entry = **found;
    entry.mAsked = mFrame;
    if ( entry.mSeen == seen )
        return entry.mTaken ? OptRef<const GpuImpostor>( *entry.mTaken ) : nullopt;

    // To be taken; while it waits, what is seen of it is itself.
    const auto never = [&] {
        entry.mSeen = seen;
        entry.mTaken.reset();
        return nullopt;
    };
    for ( size_t mesh = 0; mesh < parts.size(); ++mesh )
    {
        if ( parts[mesh].mMaterial.mTransparent )
            return never();
        switch ( mMaterials.PollImpostor( materialOf( mesh ), parts[mesh].mPipelines ) )
        {
            case MaterialShader::State::Failed: return never();
            case MaterialShader::State::Waiting: mWaiting = true; return nullopt;
            case MaterialShader::State::Ready: break;
        }
    }
    if ( mTook )
    {
        mWaiting = true;
        return nullopt;
    }
    mTook = true;
    entry.mTaken = Take( *assetMaybe, model, parts, modelRef.Entry().Path().View(), frameFor );
    entry.mSeen = std::move( seen );
    return *entry.mTaken;
}

GpuImpostor GpuImpostors::Take( const ModelAsset& asset,
                                const GpuModel& model,
                                const vector<Part>& parts,
                                string_view label,
                                const function<WGPUBindGroup( const mat4&, vec3 )>& frameFor )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Render: take an impostor" );
    GpuImpostor impostor;
    impostor.mCentre = ( asset.mMin + asset.mMax ) * 0.5f;
    // As it turns about its middle: a cylinder.
    f32 across = 1e-3f;
    for ( const ModelMesh& mesh : asset.mMeshes )
        for ( const ModelVertex& vertex : mesh.mVertices )
            across = max( across, glm::length( vec2( vertex.mPosition.x - impostor.mCentre.x,
                                                     vertex.mPosition.z - impostor.mCentre.z ) ) );
    const f32 half = ( asset.mMax.y - asset.mMin.y ) * 0.5f;
    f32 up = 1e-3f;
    for ( const f32 height : cHeights )
        up = max( up, half * cos( height ) + across * sin( height ) );
    impostor.mDepth = glm::length( vec2( across, half ) );
    impostor.mTexel = 2.0f * max( across, up ) / ( cTexels - 2.0f * cMargin );
    // Whole texels at every level, those from above among them.
    const auto texelsOf = [&]( f32 side ) {
        const u32 least = static_cast<u32>( ceil( 2.0f * side / impostor.mTexel + 2.0f * cMargin - 1e-2f ) );
        return max( ( least + 15 ) / 16 * 16, 32u );
    };
    const uvec2 picture( texelsOf( across ), texelsOf( up ) );
    impostor.mHalf = vec2( picture ) * impostor.mTexel * 0.5f;

    const auto textureOf = [&]( ivec2 size, u32 mips, WGPUTextureFormat format ) {
        return GpuTexture(
            mGpu, GpuTextureOptions{ .mSize = size,
                                     .mMips = mips,
                                     .mFormat = format,
                                     .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding,
                                     .mLabel = label } );
    };
    const ivec2 whole( static_cast<i32>( picture.x * cSides ), static_cast<i32>( picture.y / 2 * 3 ) );
    const ivec2 large( picture * cLarger );
    array<GpuTexture, cImpostorFormats.size()> taken;
    array<GpuTexture, cImpostorFormats.size()> drawn;
    for ( size_t kind = 0; kind < taken.size(); ++kind )
    {
        taken[kind] = textureOf( whole, cLevels, cImpostorFormats[kind] );
        drawn[kind] = textureOf( large, 1, cImpostorFormats[kind] );
    }
    const GpuTexture depth = textureOf( large, 1, cDepthFormat );

    // The model as each picture's taker has it, looking down their -Z.
    vector<ObjectData> objects;
    for ( u32 at = 0; at < cPictures; ++at )
    {
        const f32 around = static_cast<f32>( at % cSides ) * glm::two_pi<f32>() / static_cast<f32>( cSides );
        const vec3 toward = TowardOf( around, cHeights[at / cSides] );
        const vec3 right = RightOf( around );
        const mat4 turn( glm::transpose( mat3( right, glm::cross( toward, right ), toward ) ) );
        for ( const Part& part : parts )
            objects.push_back( ObjectData{ .mModel = glm::translate( turn, -impostor.mCentre ),
                                           .mNormal = turn,
                                           .mBends = part.mMaterial.mBends & 0xffu } );
    }
    const GpuBuffer objectBuffer( mGpu, WGPUBufferUsage_Storage, AsBytes( objects ), "impostor" );
    const GpuBuffer skinBuffer( mGpu, WGPUBufferUsage_Storage, sizeof( mat4 ), "impostor" );
    const GpuBindGroupHandle objectGroup =
        CreateGroup( mGpu, "impostor", mSceneObjects,
                     vector<WGPUBindGroupEntry>{ BufferBinding( 0, objectBuffer ), BufferBinding( 1, skinBuffer ) } );
    // Nearer is greater, as in any depth of the engine's.
    mat4 projection( 1.0f );
    projection[0][0] = 1.0f / impostor.mHalf.x;
    projection[1][1] = 1.0f / impostor.mHalf.y;
    projection[2][2] = 0.5f / impostor.mDepth;
    projection[3][2] = 0.5f;
    const WGPUBindGroup frameGroup = frameFor( projection, vec3( 0.0f, 0.0f, impostor.mDepth * 1000.0f ) );

    // Where each picture goes, then each level's whole.
    vector<ShrinkData> shrinks;
    for ( u32 at = 0; at < cPictures; ++at )
        shrinks.push_back( at < cSides ? ShrinkData{ .mCorner = uvec2( at * picture.x, 0u ), .mBy = cLarger }
                                       : ShrinkData{ .mCorner = uvec2( ( at - cSides ) * picture.x / 2, picture.y ),
                                                     .mBy = cLarger * 2 } );
    shrinks.push_back( ShrinkData{ .mCorner = uvec2( 0u ), .mBy = 2 } );
    vector<byte> shrinkBytes( shrinks.size() * cUniformStride );
    for ( size_t at = 0; at < shrinks.size(); ++at )
        ranges::copy( AsBytes( shrinks[at] ), shrinkBytes.begin() + static_cast<i64>( at * cUniformStride ) );
    const GpuBuffer shrinkBuffer( mGpu, WGPUBufferUsage_Uniform, span<const byte>( shrinkBytes ), "impostor" );

    const GpuCommandEncoderHandle encoder( wgpuDeviceCreateCommandEncoder( mGpu.Device(), nullptr ) );
    const auto shrink = [&]( size_t kind, WGPUTextureView from, WGPUTextureView into, size_t which, bool clear,
                             uvec2 size ) {
        WGPUBindGroupEntry uniform = BufferBinding( 0, shrinkBuffer );
        uniform.size = sizeof( ShrinkData );
        const GpuBindGroupHandle group =
            CreateGroup( mGpu, "impostor made smaller", mShrinkLayout.Get(),
                         vector<WGPUBindGroupEntry>{ uniform, TextureBinding( 1, from ) } );
        const WGPURenderPassColorAttachment color = Onto( into, clear );
        WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
        descriptor.label = ToGpuString( "impostor made smaller" );
        descriptor.colorAttachmentCount = 1;
        descriptor.colorAttachments = &color;
        const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder.Get(), &descriptor ) );
        const vec2 corner( shrinks[which].mCorner );
        wgpuRenderPassEncoderSetViewport( pass.Get(), corner.x, corner.y, static_cast<f32>( size.x ),
                                          static_cast<f32>( size.y ), 0.0f, 1.0f );
        wgpuRenderPassEncoderSetPipeline( pass.Get(), mShrinkPipelines[kind].Get() );
        const u32 offset = static_cast<u32>( which * cUniformStride );
        wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, group.Get(), 1, &offset );
        wgpuRenderPassEncoderDraw( pass.Get(), 3, 1, 0, 0 );
        wgpuRenderPassEncoderEnd( pass.Get() );
    };
    for ( size_t kind = 0; kind < taken.size(); ++kind )
    {
        const GpuTextureViewHandle largest = taken[kind].MakeLayerView( 0, 0 );
        for ( u32 at = 0; at < cPictures; ++at )
        {
            {
                const WGPURenderPassColorAttachment color = Onto( drawn[kind].View(), true );
                WGPURenderPassDepthStencilAttachment near = WGPU_RENDER_PASS_DEPTH_STENCIL_ATTACHMENT_INIT;
                near.view = depth.View();
                near.depthLoadOp = WGPULoadOp_Clear;
                near.depthStoreOp = WGPUStoreOp_Discard;
                near.depthClearValue = 0.0f;
                WGPURenderPassDescriptor descriptor = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
                descriptor.label = ToGpuString( "impostor" );
                descriptor.colorAttachmentCount = 1;
                descriptor.colorAttachments = &color;
                descriptor.depthStencilAttachment = &near;
                const GpuRenderPassHandle pass( wgpuCommandEncoderBeginRenderPass( encoder.Get(), &descriptor ) );
                wgpuRenderPassEncoderSetBindGroup( pass.Get(), 0, frameGroup, 0, nullptr );
                wgpuRenderPassEncoderSetBindGroup( pass.Get(), 1, objectGroup.Get(), 0, nullptr );
                model.Bind( pass.Get() );
                for ( u32 mesh = 0; mesh < parts.size(); ++mesh )
                {
                    wgpuRenderPassEncoderSetPipeline( pass.Get(), parts[mesh].mPipelines[kind] );
                    wgpuRenderPassEncoderSetBindGroup( pass.Get(), 2, parts[mesh].mMaterial.mGroup.Get(), 0, nullptr );
                    model.Draw( pass.Get(), mesh, 0, at * static_cast<u32>( parts.size() ) + mesh );
                }
                wgpuRenderPassEncoderEnd( pass.Get() );
            }
            shrink( kind, drawn[kind].View(), largest.Get(), at, at == 0, at < cSides ? picture : picture / 2u );
        }
        for ( u32 level = 1; level < cLevels; ++level )
            shrink( kind, taken[kind].MakeLayerView( 0, level - 1 ).Get(), taken[kind].MakeLayerView( 0, level ).Get(),
                    cPictures, true, uvec2( taken[kind].MipSize( level ) ) );
    }
    mGpu.Submit( encoder );

    f32 sway = 0;
    for ( const Part& part : parts )
        sway = max( sway, glm::unpackUnorm4x8( part.mMaterial.mBends ).y );
    impostor.mMaterial.mPipeline = mPipeline.Get();
    impostor.mMaterial.mShadowPipelines = { mShadowPipeline.Get(), nullptr };
    impostor.mMaterial.mDepthPipelines = { mDepthPipeline.Get(), nullptr };
    impostor.mMaterial.mDoubleSided = true;
    impostor.mMaterial.mCutout = true;
    impostor.mMaterial.mGeneration = ++mTakes;
    // All of it leans at once; its leaves are too far off to be seen to
    // tremble.
    impostor.mMaterial.mBends = glm::packUnorm4x8( vec4( 0.0f, sway, 0.0f, 0.0f ) );
    impostor.mMaterial.mGroup = CreateGroup(
        mGpu, label, mLayout.Get(),
        vector<WGPUBindGroupEntry>{ TextureBinding( 0, taken[0].View() ), TextureBinding( 1, taken[1].View() ),
                                    TextureBinding( 2, taken[2].View() ), SamplerBinding( 3, mSampler.Get() ) } );
    return impostor;
}
}
