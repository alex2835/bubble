// Jolt's jobs on the process's pool: the physics module's own.
#pragma once
#include "bubble/core/jobs.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/function.hpp"
#include "bubble/types/thread.hpp"
// clang-format off
#include <Jolt/Jolt.h>
// clang-format on
#include <Jolt/Core/FixedSizeFreeList.h>
#include <Jolt/Core/JobSystemWithBarrier.h>
#include <Jolt/Core/Semaphore.h>

namespace bubble::physics
{
// A step's work cut by Jolt into jobs, taken by the pool's threads while the
// step runs. What comes of a step does not depend on how many threads there
// were, to the bit: Jolt's own promise, and a snapshot's need.
class PoolJobs final : public JPH::JobSystemWithBarrier
{
public:
    explicit PoolJobs( Jobs& jobs );

    // step() on the calling thread, the pool's threads taking its jobs until
    // it is done.
    void Run( const function<void()>& step );

    int GetMaxConcurrency() const override;
    JobHandle CreateJob( const char* name,
                         JPH::ColorArg color,
                         const JobFunction& work,
                         JPH::uint32 dependencies = 0 ) override;
    void CreateJobs( const char* name,
                     JPH::ColorArg color,
                     const JobFunction& work,
                     JobHandle* made,
                     JPH::uint32 count,
                     JPH::uint32 dependencies = 0 ) override;

protected:
    void QueueJob( Job* job ) override;
    void QueueJobs( Job** jobs, JPH::uint count ) override;
    void FreeJob( Job* job ) override;

private:
    // A thread of the pool, for as long as the step runs.
    void Help();
    // The first job waiting, held by a reference; null when none is.
    Job* TakeJob();

    Jobs& mPool;
    u32 mHelpers;
    JPH::FixedSizeFreeList<Job> mJobs;
    // One for each job queued, and one for each helper at the end.
    JPH::Semaphore mSignal;
    mutex mLock;
    vector<Job*> mQueue;
    size_t mNext = 0;
    bool mDone = true;
};
}
