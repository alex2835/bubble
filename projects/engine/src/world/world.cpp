#include "bubble/world/world.hpp"
#include "bubble/core/profile.hpp"
#include "step_blend.hpp"

namespace bubble
{
World::World( App& app, Scene scene, WorldOptions options )
    : mApp( app ),
      mLevel( options.mLevel ),
      mClock( options.mStepsPerSecond ),
      mRandom( options.mSeed ),
      mOwnedScene( std::move( scene ) ),
      mScene( *mOwnedScene ),
      mEditing( options.mEditing )
{
    Start();
}

Scope<World> World::Over( App& app, Scene& scene, WorldOptions options )
{
    return Scope<World>( new World( Borrowed{}, app, scene, options ) );
}

World::World( Borrowed, App& app, Scene& scene, WorldOptions options )
    : mApp( app ),
      mLevel( options.mLevel ),
      mClock( options.mStepsPerSecond ),
      mRandom( options.mSeed ),
      mScene( scene ),
      mEditing( options.mEditing )
{
    Start();
}

void World::Start()
{
    mBlend = CreateScope<StepBlend>();
    mScene.ListenToFields( mFieldWatch );
    for ( const ModuleType& type : mApp.Modules() )
        if ( type.mCreate and ( type.mInEditor or not mEditing ) )
            mModules.push_back( type.mCreate( *this ) );

    // Every component there is, once: whatever a module did to the scene
    // while being made is in the scene now, so what it queued goes.
    mPending.clear();
    for ( const Name component : mHookOrder )
        for ( const Entity entity : mHooks.at( component ).mAll( mScene ) )
            Queue( DataEventKind::Added, component, entity );
    DeliverDataEvents();
}

World::~World()
{
    // The scene's runtime components go first, while the modules that built
    // them are there to let go of what they hold.
    if ( mOwnedScene )
    {
        const Scene gone = std::move( *mOwnedScene );
        return;
    }
    // A scene that stays: it hears no more of this world, and keeps its data
    // and the engine's bookkeeping alone.
    for ( auto& [component, hooks] : mHooks )
        hooks.mStopListening( mScene, *hooks.mWatch );
    mScene.StopListeningToFields( mFieldWatch );
    const ComponentTypes& types = mApp.GetComponentTypes();
    vector<entt::id_type> kept;
    for ( const span<const ComponentTypes::Type> group : { types.All(), types.Internal() } )
        for ( const ComponentTypes::Type& type : group )
            kept.push_back( type.mStorage );
    mScene.RemoveComponentsExcept( kept );
}

void World::Frame( f64 elapsed )
{
    BUBBLE_PROFILE_ZONE_NAMED( "World: frame" );
    if ( not( elapsed >= 0 ) )
        throw logic_error( format( "World::Frame( {} ): time goes forward", elapsed ) );
    mRealDt = static_cast<f32>( elapsed );
    // As it was when the frame began: a step may change it for the next.
    const f64 passed = mPaused ? elapsed : elapsed * mTimeScale;
    const u32 due = mPaused or mEditing ? 0 : mClock.Advance( passed );
    for ( u32 i = 0; i < due; ++i )
    {
        const bool last = i + 1 == due;
        if ( last )
            mBlend->Before( mScene );
        StepOnce();
        if ( last )
            mBlend->After( mScene );
        mShownWhole = false;
    }

    mFrameActions = mInput.mLatchFrame ? mInput.mLatchFrame() : Actions();
    DeliverDataEvents();
    // The data events above were about where things are; the frame's own
    // code sees where they are shown.
    mBlend->Show( mScene, Alpha() );
    // What came since the last step - a click the UI took between frames,
    // an event the last frame's own code emitted - is heard now, paused or
    // not: a menu works while the game stands.
    mEvents.Deliver();
    for ( const Phase phase :
          { Phase::Update, Phase::Animation, Phase::Transforms, Phase::Ui, Phase::Audio, Phase::Render } )
    {
        const bool real = phase == Phase::Ui or phase == Phase::Audio;
        Run( phase, static_cast<f32>( real ? elapsed : passed ) );
    }
    mBlend->Hide( mScene );
}

void World::SetTimeScale( f32 scale )
{
    if ( not( scale >= 0 and scale <= cFastest ) )
        throw logic_error( format( "World::SetTimeScale( {} ): from 0 to {}", scale, cFastest ) );
    mTimeScale = scale;
}

void World::Step()
{
    if ( mEditing )
        throw logic_error( "World::Step: an editing world never steps" );
    StepOnce();
    mBlend->Clear();
    mShownWhole = true;
}

void World::AtStep( const function<void()>& fn )
{
    if ( not mBlend->Showing() )
    {
        fn();
        return;
    }
    mBlend->Hide( mScene );
    fn();
    mBlend->Show( mScene, Alpha() );
}

void World::PutThere( Entity entity )
{
    mBlend->Put( entity );
}

void World::StepOnce()
{
    BUBBLE_PROFILE_ZONE_NAMED( "World: step" );
    const f32 dt = mClock.Dt();
    mStepActions = mInput.mLatchStep ? mInput.mLatchStep() : Actions();
    mInStep = true;
    DeliverDataEvents();
    Run( Phase::FixedUpdate, dt );
    // What scripts changed is told before the physics steps: a character put
    // elsewhere is there, not written back to where its body still was.
    DeliverDataEvents();
    Run( Phase::Physics, dt );
    mEvents.Deliver();
    mInStep = false;
    ++mSteps;
}

WorldSnapshot World::Snapshot()
{
    BUBBLE_PROFILE_ZONE();
    RequireBetweenFrames( "Snapshot" );
    DeliverDataEvents();
    vector<Ref<const ModuleSnapshot>> modules;
    for ( const Scope<Module>& module : mModules )
        modules.push_back( module->TrySnapshot() );
    return WorldSnapshot( SceneSnapshot( mScene, mApp.GetComponentTypes() ), mClock, mTimeScale, mRandom, mSteps,
                          mEvents.CopyWaiting(), CreateRef<StepMoves>( mBlend->Moves() ), std::move( modules ) );
}

void World::Restore( const WorldSnapshot& snapshot )
{
    BUBBLE_PROFILE_ZONE();
    RequireBetweenFrames( "Restore" );
    // What waited was about the scene that goes: the modules hear it all
    // anew.
    mPending.clear();
    for ( size_t at = 0; at < mModules.size(); ++at )
    {
        const bool kept = at < snapshot.mModules.size() and snapshot.mModules[at];
        mModules[at]->Restoring( kept ? OptRef<const ModuleSnapshot>( *snapshot.mModules[at] ) : nullopt );
    }
    snapshot.mScene.Restore( mScene, mApp.GetComponentTypes() );
    DeliverDataEvents();
    // The runtime built again lies in the order it was built in; the
    // original's lay in the order of its history.
    snapshot.mScene.Reorder( mScene );
    mClock = snapshot.mClock;
    mTimeScale = snapshot.mTimeScale;
    mRandom = snapshot.mRandom;
    mSteps = snapshot.mSteps;
    mBlend->SetMoves( *snapshot.mMoves );
    mShownWhole = true;
    mEvents.RestoreWaiting( snapshot.mEvents );
    for ( const Scope<Module>& module : mModules )
        module->Restored();
}

void World::RequireBetweenFrames( string_view what ) const
{
    if ( mRunning or mDelivering )
        throw logic_error( format( "World::{} from inside a {}", what, mRunning ? "phase" : "data event" ) );
}

void World::AddStep( Phase phase, function<void( f32 dt )> step )
{
    if ( mRunning )
        throw logic_error( "World::AddStep while the world runs a phase" );
    mPhases[static_cast<size_t>( phase )].push_back( std::move( step ) );
}

void World::Run( Phase phase, f32 dt )
{
    mRunning = true;
    for ( const function<void( f32 )>& step : mPhases[static_cast<size_t>( phase )] )
        step( dt );
    mRunning = false;
}

World::Hooks& World::AddHooks( Name component,
                               function<bool( const Scene&, Entity )> has,
                               function<vector<Entity>( const Scene& )> all,
                               function<void( Scene&, ComponentListener& )> stopListening )
{
    Hooks& hooks = mHooks[component];
    hooks.mHas = std::move( has );
    hooks.mAll = std::move( all );
    hooks.mStopListening = std::move( stopListening );
    hooks.mWatch = CreateScope<ComponentWatch>( *this, component );
    mHookOrder.push_back( component );
    return hooks;
}

void World::ComponentWatch::Removed( Entity entity )
{
    for ( const auto& fn : mWorld.mHooks.at( mComponent ).mGoing )
        fn( entity );
    mWorld.Queue( DataEventKind::Removed, mComponent, entity );
}

void World::FieldWatch::FieldChanged( Entity entity, Name component, Name field )
{
    mWorld.Queue( DataEventKind::Changed, component, entity, field );
}

void World::Queue( DataEventKind kind, Name component, Entity entity, Name field )
{
    // A type no module hooks has no one to tell.
    if ( mHooks.contains( component ) )
        mPending.push_back( DataEvent{ kind, component, entity, field } );
}

void World::DeliverDataEvents()
{
    if ( mDelivering )
        throw logic_error( "World: data events delivered from inside a data event" );
    mDelivering = true;
    // By position: a module that changes the scene where it hears queues
    // more, delivered in this same pass.
    for ( size_t at = 0; at < mPending.size(); ++at )
    {
        const DataEvent event = mPending[at];
        const Hooks& hooks = mHooks.at( event.mComponent );
        switch ( event.mKind )
        {
            case DataEventKind::Added:
                if ( hooks.mHas( mScene, event.mEntity ) )
                    for ( const auto& fn : hooks.mAdded )
                        fn( event.mEntity );
                break;
            case DataEventKind::Changed:
                if ( hooks.mHas( mScene, event.mEntity ) )
                    for ( const auto& [field, fn] : hooks.mChanged )
                        if ( field == event.mField )
                            fn( event.mEntity );
                break;
            case DataEventKind::Removed:
                for ( const auto& fn : hooks.mRemoved )
                    fn( event.mEntity );
                break;
        }
    }
    mPending.clear();
    mDelivering = false;
}
}
