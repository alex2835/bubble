#include "physics_jobs.hpp"
#include "bubble/types/algorithm.hpp"
#include <Jolt/Physics/PhysicsSettings.h>

namespace bubble::physics
{
namespace
{
// More of them wait for each other longer than they work.
constexpr u32 cMostHelpers = 7;
}

PoolJobs::PoolJobs( Jobs& jobs )
    : JobSystemWithBarrier( JPH::cMaxPhysicsBarriers ),
      mPool( jobs ),
      mHelpers( min( jobs.Threads() - 1, cMostHelpers ) )
{
    mJobs.Init( JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsJobs );
}

void PoolJobs::Run( const function<void()>& step )
{
    {
        const lock_guard lock( mLock );
        mDone = false;
    }
    // However the step ends, those who help are let go.
    const auto finish = [this] {
        {
            const lock_guard lock( mLock );
            mDone = true;
        }
        mSignal.Release( mHelpers );
    };
    mPool.Alongside(
        mHelpers,
        [&] {
            try
            {
                step();
            }
            catch ( ... )
            {
                finish();
                throw;
            }
            finish();
        },
        [this] { Help(); } );
    // What the step's own thread did before anyone took it.
    while ( Job* job = TakeJob() )
        job->Release();
}

int PoolJobs::GetMaxConcurrency() const
{
    return static_cast<int>( mHelpers ) + 1;
}

JPH::JobHandle PoolJobs::CreateJob( const char* name,
                                    JPH::ColorArg color,
                                    const JobFunction& work,
                                    JPH::uint32 dependencies )
{
    JPH::uint32 index = mJobs.ConstructObject( name, color, this, work, dependencies );
    // Every one of them taken: some are about to be done.
    while ( index == decltype( mJobs )::cInvalidObjectIndex )
    {
        this_thread::yield();
        index = mJobs.ConstructObject( name, color, this, work, dependencies );
    }
    Job* job = &mJobs.Get( index );
    // Held before it is queued: it may be done at once.
    JobHandle handle( job );
    if ( dependencies == 0 )
        QueueJob( job );
    return handle;
}

void PoolJobs::CreateJobs( const char* name,
                           JPH::ColorArg color,
                           const JobFunction& work,
                           JobHandle* made,
                           JPH::uint32 count,
                           JPH::uint32 dependencies )
{
    for ( JPH::uint32 at = 0; at < count; ++at )
        made[at] = CreateJob( name, color, work, dependencies );
}

void PoolJobs::QueueJob( Job* job )
{
    QueueJobs( &job, 1 );
}

void PoolJobs::QueueJobs( Job** jobs, JPH::uint count )
{
    if ( count == 0 )
        return;
    {
        const lock_guard lock( mLock );
        for ( JPH::uint at = 0; at < count; ++at )
        {
            jobs[at]->AddRef();
            mQueue.push_back( jobs[at] );
        }
    }
    mSignal.Release( min( count, mHelpers ) );
}

void PoolJobs::FreeJob( Job* job )
{
    mJobs.DestructObject( job );
}

void PoolJobs::Help()
{
    while ( true )
    {
        while ( Job* job = TakeJob() )
        {
            // Nothing, when the step's thread was there first.
            job->Execute();
            job->Release();
        }
        {
            const lock_guard lock( mLock );
            if ( mDone )
                return;
        }
        mSignal.Acquire();
    }
}

PoolJobs::Job* PoolJobs::TakeJob()
{
    const lock_guard lock( mLock );
    if ( mNext == mQueue.size() )
    {
        mQueue.clear();
        mNext = 0;
        return nullptr;
    }
    return mQueue[mNext++];
}
}
