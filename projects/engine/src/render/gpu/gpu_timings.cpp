#include "bubble/render/gpu/gpu_timings.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#ifndef __EMSCRIPTEN__
#include <webgpu/wgpu.h>
#endif

namespace bubble
{
namespace
{
constexpr u32 cMostPasses = 256;
constexpr u64 cQueryBytes = sizeof( u64 );
}

struct GpuTimings::Totals
{
    struct Row
    {
        string mLabel;
        f64 mMilliseconds = 0;
        u64 mTimes = 0;
    };
    vector<Row> mRows;
    f64 mWhole = 0;
    u64 mFrames = 0;
};

struct GpuTimings::Reading
{
    GpuBufferHandle mBuffer;
    vector<string> mLabels;
    Ref<Totals> mTotals;
    f64 mStep = 1;

    static void OnMapped( WGPUMapAsyncStatus status, WGPUStringView, void* held, void* )
    {
        const Scope<Reading> reading( static_cast<Reading*>( held ) );
        if ( status != WGPUMapAsyncStatus_Success )
            return;
        const size_t count = reading->mLabels.size() * 2;
        const auto* mapped =
            static_cast<const u64*>( wgpuBufferGetConstMappedRange( reading->mBuffer.Get(), 0, count * cQueryBytes ) );
        const auto milliseconds = [&]( u64 from, u64 to ) {
            return to > from ? static_cast<f64>( to - from ) * reading->mStep * 1e-6 : 0.0;
        };
        Totals& totals = *reading->mTotals;
        const size_t passes = reading->mLabels.size();
        for ( size_t pass = 0; pass < passes; ++pass )
        {
            // Until the next one begins: a compute pass writes its end before
            // its work is done, and the next waits for it.
            const u64 began = mapped[pass * 2];
            const u64 ended = pass + 1 < passes ? mapped[pass * 2 + 2] : mapped[pass * 2 + 1];
            auto row = ranges::find( totals.mRows, reading->mLabels[pass], &Totals::Row::mLabel );
            if ( row == totals.mRows.end() )
                row = totals.mRows.insert( row, Totals::Row{ .mLabel = reading->mLabels[pass] } );
            row->mMilliseconds += milliseconds( began, ended );
            ++row->mTimes;
        }
        totals.mWhole += milliseconds( mapped[0], mapped[passes * 2 - 1] );
        ++totals.mFrames;
        wgpuBufferUnmap( reading->mBuffer.Get() );
    }
};

GpuTimings::GpuTimings( WGPUDevice device, WGPUQueue queue ) : mDevice( device ), mTotals( CreateRef<Totals>() )
{
    WGPUQuerySetDescriptor queries = WGPU_QUERY_SET_DESCRIPTOR_INIT;
    queries.label = ToGpuString( "timings" );
    queries.type = WGPUQueryType_Timestamp;
    queries.count = cMostPasses * 2;
    mQueries = GpuQuerySetHandle( wgpuDeviceCreateQuerySet( mDevice, &queries ) );
    WGPUBufferDescriptor buffer = WGPU_BUFFER_DESCRIPTOR_INIT;
    buffer.label = ToGpuString( "timings" );
    buffer.usage = WGPUBufferUsage_QueryResolve | WGPUBufferUsage_CopySrc;
    buffer.size = u64{ cMostPasses } * 2 * cQueryBytes;
    mResolved = GpuBufferHandle( wgpuDeviceCreateBuffer( mDevice, &buffer ) );
#ifndef __EMSCRIPTEN__
    mStep = static_cast<f64>( wgpuQueueGetTimestampPeriod( queue ) );
#else
    (void)queue;
#endif
}

GpuTimings::~GpuTimings() = default;

const WGPUPassTimestampWrites* GpuTimings::Pass( string_view label )
{
    const u32 pass = static_cast<u32>( mLabels.size() );
    if ( pass == cMostPasses )
        return nullptr;
    mLabels.emplace_back( label );
    mWrites.querySet = mQueries.Get();
    mWrites.beginningOfPassWriteIndex = pass * 2;
    mWrites.endOfPassWriteIndex = pass * 2 + 1;
    return &mWrites;
}

void GpuTimings::Resolve( WGPUCommandEncoder encoder )
{
    if ( mLabels.empty() )
        return;
    const u32 count = static_cast<u32>( mLabels.size() ) * 2;
    WGPUBufferDescriptor buffer = WGPU_BUFFER_DESCRIPTOR_INIT;
    buffer.label = ToGpuString( "timings read" );
    buffer.usage = WGPUBufferUsage_CopyDst | WGPUBufferUsage_MapRead;
    buffer.size = count * cQueryBytes;
    mReading = CreateScope<Reading>( Reading{ .mBuffer = GpuBufferHandle( wgpuDeviceCreateBuffer( mDevice, &buffer ) ),
                                              .mLabels = std::move( mLabels ),
                                              .mTotals = mTotals,
                                              .mStep = mStep } );
    mLabels.clear();
    wgpuCommandEncoderResolveQuerySet( encoder, mQueries.Get(), 0, count, mResolved.Get(), 0 );
    wgpuCommandEncoderCopyBufferToBuffer( encoder, mResolved.Get(), 0, mReading->mBuffer.Get(), 0, buffer.size );
}

void GpuTimings::Read()
{
    if ( not mReading )
        return;
    const WGPUBuffer buffer = mReading->mBuffer.Get();
    const size_t bytes = mReading->mLabels.size() * 2 * cQueryBytes;
    WGPUBufferMapCallbackInfo callback = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
    callback.mode = WGPUCallbackMode_AllowProcessEvents;
    callback.callback = &Reading::OnMapped;
    // Taken back, and dropped, when it is called.
    callback.userdata1 = mReading.release();
    wgpuBufferMapAsync( buffer, WGPUMapMode_Read, 0, bytes, callback );
}

string GpuTimings::Describe() const
{
    if ( mTotals->mFrames == 0 )
        return "the GPU timed no frame";
    const f64 frames = static_cast<f64>( mTotals->mFrames );
    string text =
        format( "the GPU: {:.2f} ms a frame, from its first pass to the end of its last", mTotals->mWhole / frames );
    text += format( "\n  {:<40}{:>9}{:>9}{:>11}", "", "ms/frame", "times", "ms each" );
    vector<Totals::Row> rows = mTotals->mRows;
    ranges::sort( rows, ranges::greater{}, &Totals::Row::mMilliseconds );
    for ( const Totals::Row& row : rows )
        text += format( "\n  {:<40}{:>9.3f}{:>9.2f}{:>11.3f}", row.mLabel, row.mMilliseconds / frames,
                        static_cast<f64>( row.mTimes ) / frames, row.mMilliseconds / static_cast<f64>( row.mTimes ) );
    return text;
}
}
