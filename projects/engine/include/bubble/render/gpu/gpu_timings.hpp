#pragma once
#include "bubble/render/gpu/gpu_handle.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/types/string.hpp"

namespace bubble
{
// How long the GPU is at each pass, by the clock it writes at a pass's
// beginning and end: what bubble_runner's --timings shows under the
// processor's zones. A Gpu makes it when asked (Gpu::StartTimings). A pass
// lasts until the next one begins, so what holds the next one up is counted
// to the one before it.
class GpuTimings
{
public:
    GpuTimings( WGPUDevice device, WGPUQueue queue );
    ~GpuTimings();
    GpuTimings( const GpuTimings& ) = delete;
    GpuTimings& operator=( const GpuTimings& ) = delete;

    // What a pass's descriptor takes to be timed, until the next call; null
    // when there have been too many since the last submit.
    const WGPUPassTimestampWrites* Pass( string_view label );
    // The last command of what is about to be submitted.
    void Resolve( WGPUCommandEncoder encoder );
    // After the submit: the times come at a later Gpu::Poll.
    void Read();
    // The milliseconds from a submit's first pass to the end of its last,
    // then the passes of one label together, the longest first. A submit with
    // passes is taken for a frame: one view's drawing is one.
    string Describe() const;

private:
    struct Totals;
    struct Reading;

    WGPUDevice mDevice = nullptr;
    GpuQuerySetHandle mQueries;
    GpuBufferHandle mResolved;
    // Nanoseconds in a step of the GPU's clock.
    f64 mStep = 1;
    WGPUPassTimestampWrites mWrites = WGPU_PASS_TIMESTAMP_WRITES_INIT;
    // Of the passes since the last submit, in order.
    vector<string> mLabels;
    // Resolved and not read yet.
    Scope<Reading> mReading;
    // Shared with the answers still on their way.
    Ref<Totals> mTotals;
};
}
