#include "network_world.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/profile.hpp"
#include "bubble/data/binary.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scene/prefab_link.hpp"
#include "bubble/scripts/prefab_spawner.hpp"
#include "bubble/scripts/script_api.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/game.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
namespace
{
enum class Word : u8
{
    // The server: an entity made, gone, given to another.
    Spawned,
    Gone,
    Owner,
    // Either way: a script's event.
    Event,
};

constexpr f64 cTick = 1.0 / 30.0;
// How far behind their owner's clock others are shown: three ticks, so that
// one lost or late is not seen.
constexpr f64 cBehind = 0.1;
// Farther than anything moves in a tick: put there, not moved.
constexpr f32 cJump = 5.0f;
// The session puts the level's number before a state.
constexpr size_t cMostState = NetworkConnection::cMostState - 1;
constexpr size_t cMostShared = cMostState - 7;
constexpr size_t cMostArguments = 64 * 1024;

void Write( BinaryWriter& writer, vec3 value )
{
    writer.F32( value.x );
    writer.F32( value.y );
    writer.F32( value.z );
}

opt<vec3> TryReadVec3( BinaryReader& reader )
{
    const auto xMaybe = reader.TryF32();
    const auto yMaybe = reader.TryF32();
    const auto zMaybe = reader.TryF32();
    if ( not zMaybe or not isfinite( *xMaybe ) or not isfinite( *yMaybe ) or not isfinite( *zMaybe ) )
        return nullopt;
    return vec3( *xMaybe, *yMaybe, *zMaybe );
}

// An angle in two bytes: a two hundredth of a degree.
constexpr f32 cPi = 3.14159265f;

void WriteAngles( BinaryWriter& writer, vec3 angles )
{
    for ( const f32 angle : { angles.x, angles.y, angles.z } )
    {
        const f32 wrapped = angle - 2.0f * cPi * floor( ( angle + cPi ) / ( 2.0f * cPi ) );
        writer.U16( static_cast<u16>( static_cast<i32>( ( wrapped / cPi + 1.0f ) * 32767.0f + 0.5f ) ) );
    }
}

opt<vec3> TryReadAngles( BinaryReader& reader )
{
    vec3 angles( 0.0f );
    for ( i32 at = 0; at < 3; ++at )
    {
        const auto partMaybe = reader.TryU16();
        if ( not partMaybe )
            return nullopt;
        angles[at] = ( static_cast<f32>( *partMaybe ) / 32767.0f - 1.0f ) * cPi;
    }
    return angles;
}

quat QuatOf( vec3 angles )
{
    return RotationOf( Transform{ .mRotation = angles } );
}

// Set while bytes cross to another machine: entities go by their names there.
class OnWire
{
public:
    explicit OnWire( bool& flag ) : mFlag( flag ) { mFlag = true; }
    ~OnWire() { mFlag = false; }
    OnWire( const OnWire& ) = delete;
    OnWire& operator=( const OnWire& ) = delete;

private:
    bool& mFlag;
};
}

NetworkWorld::NetworkWorld( World& world, Ref<NetworkSession> session )
    : mWorld( world ),
      mSession( std::move( session ) )
{
    mLevel = mSession->BeginLevel( world.Level() );
    // A client's world of another level than its server's is its own.
    mServer = mSession->IsServer() or mLevel == 0;
    mPlayer = mServer and not mSession->IsServer() ? NetworkSession::cHost : mSession->LocalPlayer();
    NumberLevel( world.GetScene().Root() );
    if ( not mServer )
        mViewers[NetworkSession::cServer];

    world.OnAdded<Networked>( [this]( Entity entity ) { Added( entity ); } );
    world.OnRemoved<Networked>( [this]( Entity entity ) { Removed( entity ); } );
    world.OnChanged<Networked>( "owner"_n, [this]( Entity entity ) { OwnerChanged( entity ); } );
    world.AddStep( Phase::FixedUpdate, [this]( f32 dt ) { Step( dt ); } );
    world.AddStep( Phase::Update, [this]( f32 ) {
        mSession->Update();
        // The server went on to another level: this machine follows it.
        const auto levelMaybe = mSession->TryOtherLevel( mServer ? 0 : mLevel );
        if ( not levelMaybe or levelMaybe == mAskedMaybe )
            return;
        mAskedMaybe = levelMaybe;
        if ( const auto gameMaybe = mWorld.GetServices().TryGet<Game>() )
            gameMaybe->LoadLevel( *levelMaybe );
    } );
    world.GetServices().Add( *this );
    world.GetServices().Add<EntityNames>( *this );
}

void NetworkWorld::Restoring( OptRef<const ModuleSnapshot> )
{
    // The entities come back as added, and are numbered anew.
    mReplicas.clear();
    mNumbers.clear();
    mPlayheads.clear();
}

// ---- which entities ------------------------------------------------------------

void NetworkWorld::NumberLevel( Entity entity )
{
    const Scene& scene = mWorld.GetScene();
    if ( const auto networkedMaybe = scene.TryGet<Networked>( entity ) )
    {
        Replica& replica = Register( mNextNumber++, entity );
        replica.mOfLevel = true;
        SetOwner( replica, static_cast<u32>( max( networkedMaybe->mOwner, 0 ) ) );
    }
    // A copy: what is held for a body tells the scene.
    const span<const Entity> children = ChildrenOf( scene, entity );
    for ( const Entity child : vector<Entity>( children.begin(), children.end() ) )
        NumberLevel( child );
}

NetworkWorld::Replica& NetworkWorld::Register( u32 number, Entity entity )
{
    Replica& replica = mReplicas[number];
    replica.mEntity = entity;
    mNumbers[entity] = number;
    if ( const auto transformMaybe = mWorld.GetScene().TryGet<Transform>( entity ) )
        replica.mPose = { transformMaybe->mPosition, transformMaybe->mRotation };
    replica.mShownAt = replica.mPose.mPosition;
    return replica;
}

void NetworkWorld::Added( Entity entity )
{
    if ( mNumbers.contains( entity ) )
        return;
    const Scene& scene = mWorld.GetScene();
    if ( not mServer )
    {
        LogError( "{}: networked: made on a client, so it is on this machine alone - the server spawns what every "
                  "machine is to have",
                  Describe( scene, entity ) );
        return;
    }
    const auto instanceMaybe = scene.TryGet<PrefabInstance>( entity );
    Replica& replica = Register( mNextNumber++, entity );
    if ( instanceMaybe )
        replica.mPrefab = instanceMaybe->mPrefab;
    else if ( mSession->Status() == NetworkStatus::Hosting )
        LogError( "{}: networked: neither of the level nor the root of a prefab spawned, so no other machine has it",
                  Describe( scene, entity ) );
    SetOwner( replica, static_cast<u32>( max( scene.Get<Networked>( entity ).mOwner, 0 ) ) );
}

void NetworkWorld::Removed( Entity entity )
{
    const auto found = mNumbers.find( entity );
    // One the server took away is forgotten already.
    if ( found == mNumbers.end() )
        return;
    const u32 number = found->second;
    mNumbers.erase( found );
    const bool ofLevel = mReplicas.at( number ).mOfLevel;
    mReplicas.erase( number );
    if ( not mServer )
    {
        LogError(
            "networked: an entity destroyed on a client is still on every other machine: the server destroys it" );
        return;
    }
    if ( ofLevel )
        mGoneOfLevel.push_back( number );
    BinaryWriter writer;
    writer.U8( static_cast<u8>( Word::Gone ) );
    writer.U32( number );
    const string gone = writer.Take();
    for ( auto& [player, viewer] : mViewers )
        if ( viewer.mKnown.erase( number ) != 0 )
            mSession->Send( player, gone );
}

void NetworkWorld::OwnerChanged( Entity entity )
{
    const auto found = mNumbers.find( entity );
    if ( found == mNumbers.end() )
        return;
    Replica& replica = mReplicas.at( found->second );
    Scene& scene = mWorld.GetScene();
    const u32 owner = static_cast<u32>( max( scene.Get<Networked>( entity ).mOwner, 0 ) );
    if ( owner == replica.mOwner )
        return;
    if ( not mServer )
    {
        LogError( "{}: networked.owner is the server's to set", Describe( scene, entity ) );
        scene.Get<Networked>( entity ).mOwner = static_cast<i32>( replica.mOwner );
        return;
    }
    SetOwner( replica, owner );
    BinaryWriter writer;
    writer.U8( static_cast<u8>( Word::Owner ) );
    writer.U32( found->second );
    writer.U32( owner );
    const string given = writer.Take();
    for ( auto& [player, viewer] : mViewers )
        if ( viewer.mKnown.contains( found->second ) )
            mSession->Send( player, given );
}

void NetworkWorld::SetOwner( Replica& replica, u32 owner )
{
    replica.mOwner = owner;
    replica.mSamples.clear();
    HoldBody( replica );
}

// A body simulated here would fall from where its owner's machine has it:
// it goes where its transform does, as a kinematic one, and pushes others.
void NetworkWorld::HoldBody( Replica& replica )
{
    Scene& scene = mWorld.GetScene();
    const ComponentTypes& types = mWorld.GetApp().GetComponentTypes();
    const bool hold = not MovedHere( replica );
    if ( hold == replica.mHeld )
        return;
    auto typeMaybe = types.TryFind( "rigid_body"_n );
    MetaAny body = typeMaybe ? typeMaybe->mGet( scene, replica.mEntity ) : MetaAny();
    if ( not body )
    {
        typeMaybe = types.TryFind( "character_controller"_n );
        body = typeMaybe ? typeMaybe->mGet( scene, replica.mEntity ) : MetaAny();
    }
    if ( not body )
        return;
    if ( hold )
    {
        const auto valueMaybe =
            types.GetReflection().TryGet( body, "kinematic"_n ).and_then( [&]( const MetaAny& value ) {
                return types.GetReflection().TryToValue( value );
            } );
        const auto kinematicMaybe = valueMaybe ? valueMaybe->TryAs<bool>() : nullopt;
        if ( not kinematicMaybe or *kinematicMaybe )
            return;
    }
    replica.mHeld = hold;
    (void)types.TrySetField( scene, replica.mEntity, *typeMaybe, *FieldPath::TryParse( "kinematic" ),
                             MetaAny( Value( hold ) ) );
}

bool NetworkWorld::IsMine( Entity entity ) const
{
    if ( const auto found = mNumbers.find( entity ); found != mNumbers.end() )
        return MovedHere( mReplicas.at( found->second ) );
    // Spawned this very step: the number comes with the next turn.
    const auto networkedMaybe = mWorld.GetScene().TryGet<Networked>( entity );
    return networkedMaybe and IsMovedHere( static_cast<u32>( max( networkedMaybe->mOwner, 0 ) ) );
}

vec3 NetworkWorld::VelocityOf( Entity entity ) const
{
    const auto found = mNumbers.find( entity );
    return found == mNumbers.end() ? vec3( 0.0f ) : mReplicas.at( found->second ).mVelocity;
}

opt<string> NetworkWorld::TryNameOf( Entity entity ) const
{
    if ( not mOnWire )
        return nullopt;
    const Scene& scene = mWorld.GetScene();
    for ( Entity at = entity; at != Entity::Null; at = ParentOf( scene, at ) )
        if ( const auto found = mNumbers.find( at ); found != mNumbers.end() )
        {
            string name = format( "{}{}", cMark, found->second );
            return at == entity ? name : name + "/" + RelativePath( scene, at, entity ).mPath.String();
        }
    return nullopt;
}

Entity NetworkWorld::Find( string_view name ) const
{
    const size_t slash = name.find( '/' );
    const auto numberMaybe = TryParse<u32>( name.substr( 1, slash == string_view::npos ? slash : slash - 1 ) );
    const auto found = numberMaybe ? mReplicas.find( *numberMaybe ) : mReplicas.end();
    const Scene& scene = mWorld.GetScene();
    if ( found == mReplicas.end() or not scene.Alive( found->second.mEntity ) )
        return Entity::Null;
    if ( slash == string_view::npos )
        return found->second.mEntity;
    auto pathMaybe = Text::TryFrom( name.substr( slash + 1 ) );
    if ( not pathMaybe )
        return Entity::Null;
    return TryResolve( scene, EntityPath{ std::move( *pathMaybe ) }, found->second.mEntity ).value_or( Entity::Null );
}

// ---- the step ------------------------------------------------------------------

void NetworkWorld::Step( f32 dt )
{
    BUBBLE_PROFILE_ZONE_NAMED( "Network" );
    mTime += f64{ dt };
    Scene& scene = mWorld.GetScene();
    for ( const u32 player : exchange( mLeft, {} ) )
    {
        vector<Entity> gone;
        for ( const auto& [number, replica] : mReplicas )
            if ( replica.mOwner == player and not replica.mOfLevel and scene.Alive( replica.mEntity ) )
                gone.push_back( replica.mEntity );
        for ( const Entity entity : gone )
            scene.Destroy( entity );
    }
    if ( not mEntered )
    {
        mEntered = true;
        mSession->EnterLevel();
        if ( mServer and mPlayer != NetworkSession::cServer )
            TellScripts( "on_player_joined"_n, mPlayer );
    }
    mSession->Update();
    if ( mServer )
        ClientsChange();
    HearAll();
    for ( const Happened& happened : exchange( mHere, {} ) )
        Deliver( happened );
    for ( const NetworkSession::Message& state : mSession->TakeStates() )
        HearState( state );
    MoveOthers( dt );
    SendEvents();

    // Where things are after the last step, on the tick.
    if ( f64 ticks = floor( mTime / cTick ); ticks > floor( ( mTime - f64{ dt } ) / cTick ) )
    {
        NoticeChanges();
        SendAll();
    }
}

void NetworkWorld::TellScripts( Name callback, u32 player )
{
    mWorld.GetScene().ForEach<Script>( [&]( Entity entity, const Script& ) {
        mWorld.GetEvents().Emit( ScriptCall{ entity, callback, { static_cast<f64>( player ) } } );
    } );
}

void NetworkWorld::ClientsChange()
{
    for ( const NetworkSession::Change& change : mSession->TakeChanges() )
    {
        if ( not change.mJoined )
        {
            mViewers.erase( change.mPlayer );
            mLeft.push_back( change.mPlayer );
            TellScripts( "on_player_left"_n, change.mPlayer );
            continue;
        }
        mViewers[change.mPlayer];
        for ( const u32 number : mGoneOfLevel )
        {
            BinaryWriter writer;
            writer.U8( static_cast<u8>( Word::Gone ) );
            writer.U32( number );
            mSession->Send( change.mPlayer, writer.Take() );
        }
        TellScripts( "on_player_joined"_n, change.mPlayer );
    }
}

// ---- hearing -------------------------------------------------------------------

bool NetworkWorld::IsStarting( Entity entity ) const
{
    const Scene& scene = mWorld.GetScene();
    if ( not scene.Alive( entity ) or not scene.Has<Script>( entity ) )
        return false;
    const auto runtimeMaybe = scene.TryGet<ScriptInstance>( entity );
    return not runtimeMaybe or
           ( runtimeMaybe->mAssetRef and not runtimeMaybe->mInstanceHandle and not runtimeMaybe->mFailed );
}

void NetworkWorld::HearAll()
{
    for ( NetworkSession::Message& message : mSession->TakeMessages() )
        mIncoming.push_back( std::move( message ) );
    erase_if( mJustSpawned, [this]( Entity entity ) { return not IsStarting( entity ); } );
    while ( not mIncoming.empty() )
    {
        const string_view bytes = mIncoming.front().mBytes;
        if ( not mJustSpawned.empty() and bytes.starts_with( static_cast<char>( Word::Event ) ) )
            return;
        const NetworkSession::Message message = std::move( mIncoming.front() );
        mIncoming.pop_front();
        Hear( message );
    }
}

void NetworkWorld::Hear( const NetworkSession::Message& message )
{
    BinaryReader reader( message.mBytes );
    const auto wordMaybe = reader.TryU8();
    if ( not wordMaybe )
        return;
    if ( *wordMaybe == static_cast<u8>( Word::Event ) )
    {
        const auto nameMaybe = reader.TryText();
        const auto argsMaybe = reader.TryText();
        if ( argsMaybe and argsMaybe->size() <= cMostArguments )
            Deliver( Happened{ .mFrom = message.mFrom, .mName = string( *nameMaybe ), .mArgs = string( *argsMaybe ) } );
        return;
    }
    // The rest is for the server to say.
    if ( mServer )
        return;
    if ( *wordMaybe == static_cast<u8>( Word::Spawned ) )
    {
        HearSpawned( reader );
        return;
    }
    const auto numberMaybe = reader.TryU32();
    const auto found = numberMaybe ? mReplicas.find( *numberMaybe ) : mReplicas.end();
    if ( found == mReplicas.end() )
        return;
    Scene& scene = mWorld.GetScene();
    const Entity entity = found->second.mEntity;
    if ( *wordMaybe == static_cast<u8>( Word::Gone ) )
    {
        mNumbers.erase( entity );
        mReplicas.erase( found );
        if ( scene.Alive( entity ) )
            scene.Destroy( entity );
    }
    else if ( const auto ownerMaybe = reader.TryU32();
              *wordMaybe == static_cast<u8>( Word::Owner ) and ownerMaybe and scene.Has<Networked>( entity ) )
    {
        scene.Get<Networked>( entity ).mOwner = static_cast<i32>( *ownerMaybe );
        SetOwner( found->second, *ownerMaybe );
        // The server knows nothing yet of what this machine makes of it.
        mViewers.at( NetworkSession::cServer ).mKnown.erase( *numberMaybe );
    }
}

u64 NetworkWorld::SendSpawned( u32 player, u32 number, const Replica& replica )
{
    const Scene& scene = mWorld.GetScene();
    const auto transformMaybe = scene.TryGet<Transform>( replica.mEntity );
    const Entity parent = ParentOf( scene, replica.mEntity );
    string parentName;
    {
        const OnWire onWire( mOnWire );
        parentName = TryNameOf( parent ).value_or( PathOf( scene, parent ).mPath.String() );
    }
    BinaryWriter writer;
    writer.U8( static_cast<u8>( Word::Spawned ) );
    writer.U32( number );
    writer.U64( replica.mPrefab.mHigh );
    writer.U64( replica.mPrefab.mLow );
    writer.U32( replica.mOwner );
    writer.Text( parentName );
    writer.Text( NameOf( scene, replica.mEntity ).String() );
    Write( writer, replica.mPose.mPosition );
    Write( writer, replica.mPose.mRotation );
    Write( writer, transformMaybe ? transformMaybe->mScale : vec3( 1.0f ) );
    writer.U8( static_cast<u8>( replica.mShared.size() ) );
    for ( const Shared& shared : replica.mShared )
    {
        writer.U8( shared.mVersion != 0 ? 1 : 0 );
        writer.Text( shared.mBytes );
    }
    return mSession->Send( player, writer.Take() );
}

void NetworkWorld::HearSpawned( BinaryReader& reader )
{
    const auto numberMaybe = reader.TryU32();
    const auto highMaybe = reader.TryU64();
    const auto lowMaybe = reader.TryU64();
    const auto ownerMaybe = reader.TryU32();
    const auto parentMaybe = reader.TryText();
    const auto nameMaybe = reader.TryText();
    const auto positionMaybe = TryReadVec3( reader );
    const auto rotationMaybe = TryReadVec3( reader );
    const auto scaleMaybe = TryReadVec3( reader );
    const auto countMaybe = reader.TryU8();
    if ( not countMaybe or not nameMaybe or not positionMaybe or not rotationMaybe or not scaleMaybe or
         mReplicas.contains( *numberMaybe ) )
        return;

    Scene& scene = mWorld.GetScene();
    Entity parent = Entity::Null;
    if ( parentMaybe->starts_with( cMark ) )
        parent = Find( *parentMaybe );
    else if ( auto pathMaybe = Text::TryFrom( *parentMaybe ) )
        parent = TryResolve( scene, EntityPath{ std::move( *pathMaybe ) } ).value_or( Entity::Null );
    if ( parent == Entity::Null )
        parent = scene.Root();
    const AssetId prefabId{ .mHigh = *highMaybe, .mLow = *lowMaybe };
    const auto entityMaybe = mWorld.Get<PrefabSpawner>().TrySpawn( prefabId, parent );
    if ( not entityMaybe )
    {
        LogError( "network: the server's entity cannot be made here: {}", entityMaybe.error() );
        return;
    }
    const Entity entity = *entityMaybe;
    if ( const auto wantedMaybe = Text::TryFrom( *nameMaybe ) )
        (void)Rename( scene, entity, *wantedMaybe );
    const Transform placed{ .mPosition = *positionMaybe, .mRotation = *rotationMaybe, .mScale = *scaleMaybe };
    if ( const auto transformMaybe = scene.TryGet<Transform>( entity ) )
        *transformMaybe = placed;
    else
        scene.Add<Transform>( entity, placed );
    if ( const auto networkedMaybe = scene.TryGet<Networked>( entity ) )
        networkedMaybe->mOwner = static_cast<i32>( *ownerMaybe );
    else
        scene.Add<Networked>( entity, Networked{ .mOwner = static_cast<i32>( *ownerMaybe ) } );

    mJustSpawned.push_back( entity );
    Replica& replica = Register( *numberMaybe, entity );
    replica.mPrefab = prefabId;
    for ( u32 i = 0; i < *countMaybe; ++i )
    {
        const auto hasMaybe = reader.TryU8();
        const auto bytesMaybe = reader.TryText();
        if ( not bytesMaybe )
            break;
        replica.mShared.push_back( Shared{ .mBytes = string( *bytesMaybe ), .mVersion = *hasMaybe != 0 ? 1u : 0u } );
    }
    SetOwner( replica, *ownerMaybe );
}

void NetworkWorld::HearState( const NetworkSession::Message& message )
{
    BinaryReader reader( message.mBytes );
    while ( reader.Left() > 0 )
    {
        const auto numberMaybe = reader.TryU32();
        const auto whatMaybe = reader.TryU8();
        if ( not whatMaybe )
            return;
        const auto found = mReplicas.find( *numberMaybe );
        // A client speaks for what is its own; the server for all the rest.
        const bool heard = found != mReplicas.end() and ( mServer ? found->second.mOwner == message.mFrom
                                                                  : not MovedHere( found->second ) or *whatMaybe != 0 );
        if ( *whatMaybe == 0 )
        {
            const auto timeMaybe = reader.TryU32();
            const auto positionMaybe = TryReadVec3( reader );
            const auto anglesMaybe = TryReadAngles( reader );
            if ( not timeMaybe or not positionMaybe or not anglesMaybe )
                return;
            if ( heard )
                PushSample( found->second, *timeMaybe / 1000.0, Pose{ *positionMaybe, *anglesMaybe } );
            continue;
        }
        const auto lengthMaybe = reader.TryU16();
        const auto bytesMaybe = lengthMaybe ? reader.TryBytes( *lengthMaybe ) : nullopt;
        if ( not bytesMaybe )
            return;
        if ( heard )
            TakeShared( found->second, *whatMaybe - 1u, *bytesMaybe );
    }
}

opt<ScriptInstanceHandle> NetworkWorld::TryInstance( const Replica& replica ) const
{
    const auto runtimeMaybe = mWorld.GetScene().TryGet<ScriptInstance>( replica.mEntity );
    if ( not runtimeMaybe or not runtimeMaybe->mInstanceHandle )
        return nullopt;
    return runtimeMaybe->mInstanceHandle;
}

void NetworkWorld::Refresh( Replica& replica, ScriptInstanceHandle instanceHandle )
{
    ScriptRuntime::SharedNames names = mWorld.Get<ScriptRuntime>().SharedOf( instanceHandle );
    if ( names == replica.mNames and replica.mShared.size() == names.mSynced.size() + names.mOwned.size() )
        return;
    // Another set of names: what was known of the old ones is of no use,
    // unless there were none - then it is what the server sent ahead.
    if ( replica.mNames != ScriptRuntime::SharedNames{} )
        replica.mShared.clear();
    replica.mNames = std::move( names );
    constexpr size_t cMost = 254;
    replica.mShared.resize( min( replica.mNames.mSynced.size() + replica.mNames.mOwned.size(), cMost ) );
}

const string& NetworkWorld::NameOfShared( const Replica& replica, size_t index ) const
{
    const size_t synced = replica.mNames.mSynced.size();
    return index < synced ? replica.mNames.mSynced[index] : replica.mNames.mOwned[index - synced];
}

void NetworkWorld::Lay( const LuaTable& self, const Replica& replica, size_t index )
{
    const string& name = NameOfShared( replica, index );
    const OnWire onWire( mOnWire );
    const auto valueMaybe = mWorld.Get<ScriptRuntime>().Lua().TryDecode( replica.mShared[index].mBytes );
    if ( valueMaybe )
        self.RawSet( name, *valueMaybe );
    else
        LogError( "{}: {} came over the network and does not read: {}", Describe( mWorld.GetScene(), replica.mEntity ),
                  name, valueMaybe.error() );
}

void NetworkWorld::TakeShared( Replica& replica, size_t index, string_view bytes )
{
    const auto instanceMaybe = TryInstance( replica );
    if ( instanceMaybe )
        Refresh( replica, *instanceMaybe );
    // Its script is not in yet: a client keeps what comes until it is, a
    // server does not know yet what is whose.
    else if ( mServer )
        return;
    else if ( index >= replica.mShared.size() )
        replica.mShared.resize( index + 1 );
    if ( index >= replica.mShared.size() or ( mServer and index < replica.mNames.mSynced.size() ) )
        return;
    Shared& shared = replica.mShared[index];
    if ( shared.mVersion != 0 and shared.mBytes == bytes )
        return;
    shared.mBytes = bytes;
    ++shared.mVersion;
    if ( not instanceMaybe )
        return;
    const LuaTable self = mWorld.Get<ScriptRuntime>().Self( *instanceMaybe );
    Lay( self, replica, index );
    TellSynced( *instanceMaybe, NameOfShared( replica, index ) );
}

void NetworkWorld::Starting( Entity entity, ScriptInstanceHandle instanceHandle )
{
    const auto found = mNumbers.find( entity );
    if ( found == mNumbers.end() )
        return;
    Replica& replica = mReplicas.at( found->second );
    Refresh( replica, instanceHandle );
    const LuaTable self = mWorld.Get<ScriptRuntime>().Self( instanceHandle );
    for ( size_t index = 0; index < replica.mShared.size(); ++index )
    {
        const bool writtenHere = index < replica.mNames.mSynced.size() ? mServer : MovedHere( replica );
        if ( not writtenHere and replica.mShared[index].mVersion != 0 )
            Lay( self, replica, index );
    }
}

void NetworkWorld::TellSynced( ScriptInstanceHandle instanceHandle, const string& name )
{
    ScriptRuntime& runtime = mWorld.Get<ScriptRuntime>();
    const vector<string>& callbacks = runtime.Callbacks();
    const auto at = ranges::find( callbacks, "on_synced" );
    if ( at != callbacks.end() )
        runtime.Call( instanceHandle, static_cast<u32>( at - callbacks.begin() ), name );
}

// ---- events --------------------------------------------------------------------

string NetworkWorld::Encoded( const LuaRest& args, const string& name )
{
    LuaState& lua = mWorld.Get<ScriptRuntime>().Lua();
    LuaTable table = lua.NewTable();
    // With their number: one that is nil in the middle leaves a hole.
    table["n"] = static_cast<f64>( args.mValues.size() );
    for ( size_t at = 0; at < args.mValues.size(); ++at )
        table.RawSet( static_cast<i32>( at + 1 ), args.mValues[at] );
    const OnWire onWire( mOnWire );
    auto bytesMaybe = lua.TryEncode( table );
    if ( not bytesMaybe )
        throw LuaError( format( "network event \"{}\": argument {}", name, bytesMaybe.error() ) );
    if ( bytesMaybe->size() > cMostArguments )
        throw LuaError( format( "network event \"{}\": its arguments take {} bytes, {} at most", name,
                                bytesMaybe->size(), cMostArguments ) );
    return std::move( *bytesMaybe );
}

string NetworkWorld::EventMessage( const string& name, string_view args )
{
    BinaryWriter writer;
    writer.U8( static_cast<u8>( Word::Event ) );
    writer.Text( name );
    writer.Text( args );
    return writer.Take();
}

void NetworkWorld::ToServer( const string& name, const LuaRest& args )
{
    string encoded = Encoded( args, name );
    if ( mServer )
        mHere.push_back( Happened{ .mFrom = mPlayer, .mName = name, .mArgs = std::move( encoded ) } );
    else
        mSession->Send( NetworkSession::cServer, EventMessage( name, encoded ) );
}

void NetworkWorld::ToAll( const string& name, const LuaRest& args )
{
    if ( not mServer )
        throw LuaError( format( "network.to_all( \"{}\" ) is the server's: tell it with network.to_server, and it "
                                "tells the others",
                                name ) );
    string encoded = Encoded( args, name );
    if ( const vector<u32> players = mSession->ClientsInLevel(); not players.empty() )
        mOutgoing.push_back( Outgoing{ .mPlayers = players, .mMessage = EventMessage( name, encoded ) } );
    mHere.push_back( Happened{ .mFrom = NetworkSession::cServer, .mName = name, .mArgs = std::move( encoded ) } );
}

void NetworkWorld::ToPlayer( u32 player, const string& name, const LuaRest& args )
{
    if ( not mServer )
        throw LuaError( format( "network.to_player( {}, \"{}\" ) is the server's", player, name ) );
    string encoded = Encoded( args, name );
    if ( player == mPlayer )
        mHere.push_back( Happened{ .mFrom = NetworkSession::cServer, .mName = name, .mArgs = std::move( encoded ) } );
    // One who left meanwhile hears nothing.
    else if ( mViewers.contains( player ) )
        mOutgoing.push_back( Outgoing{ .mPlayers = { player }, .mMessage = EventMessage( name, encoded ) } );
}

void NetworkWorld::SendEvents()
{
    const vector<Outgoing> outgoing = exchange( mOutgoing, {} );
    if ( outgoing.empty() )
        return;
    for ( auto& [player, viewer] : mViewers )
        for ( auto& [number, replica] : mReplicas )
            (void)TryTell( player, viewer, number, replica );
    for ( const Outgoing& event : outgoing )
        for ( const u32 player : event.mPlayers )
            if ( mViewers.contains( player ) )
                mSession->Send( player, event.mMessage );
}

void NetworkWorld::Deliver( const Happened& happened )
{
    ScriptRuntime& runtime = mWorld.Get<ScriptRuntime>();
    LuaState& lua = runtime.Lua();
    expected<LuaValue, string> argsMaybe;
    {
        const OnWire onWire( mOnWire );
        argsMaybe = lua.TryDecode( happened.mArgs );
    }
    if ( not argsMaybe or not argsMaybe->Is( LuaKind::Table ) )
    {
        LogWarning( "network event \"{}\" from {} does not read", happened.mName, happened.mFrom );
        return;
    }
    const LuaTable table( *argsMaybe );
    LuaRest args;
    args.mValues.push_back( lua.Value( static_cast<f64>( happened.mFrom ) ) );
    const f64 count = min( table.RawGet( "n" ).TryAs<f64>().value_or( 0 ), 64.0 );
    for ( i32 at = 1; at <= count; ++at )
        args.mValues.push_back( table.RawGet( at ) );
    runtime.EmitWith( EventOf( happened.mName ), args );
}

// ---- moving what others move ---------------------------------------------------

void NetworkWorld::PushSample( Replica& replica, f64 time, const Pose& pose )
{
    // Its owner's clock as heard here: late by the way there and what the
    // network adds now and then, evened out.
    Playhead& playhead = mPlayheads[replica.mOwner];
    if ( const f64 off = time - cBehind - playhead.mAt; playhead.mNewest < 0 or abs( off ) > 0.3 )
        playhead.mAt = time - cBehind;
    else if ( time > playhead.mNewest )
        playhead.mAt += off * 0.05;
    playhead.mNewest = time;

    // Nothing is sent of what stands: it stood there until a tick ago.
    const f64 before = time - cTick;
    if ( replica.mSamples.empty() )
        replica.mSamples.push_back( Sample{ .mTime = before, .mPose = replica.mPose } );
    else if ( replica.mSamples.back().mTime >= time )
        return;
    else if ( replica.mSamples.back().mTime < time - cBehind )
        replica.mSamples.push_back( Sample{ .mTime = before, .mPose = replica.mSamples.back().mPose } );
    replica.mSamples.push_back( Sample{ .mTime = time, .mPose = pose } );
    replica.mPose = pose;
    replica.mPoseTime = time;
    ++replica.mPoseVersion;
}

void NetworkWorld::MoveOthers( f32 dt )
{
    Scene& scene = mWorld.GetScene();
    for ( auto& [owner, playhead] : mPlayheads )
        playhead.mAt += f64{ dt };
    for ( auto& [number, replica] : mReplicas )
    {
        const auto transformMaybe = scene.TryGet<Transform>( replica.mEntity );
        if ( not transformMaybe )
            continue;
        if ( not MovedHere( replica ) and not replica.mSamples.empty() )
        {
            const f64 at = mPlayheads[replica.mOwner].mAt;
            deque<Sample>& samples = replica.mSamples;
            while ( samples.size() > 1 and samples[1].mTime <= at )
                samples.pop_front();
            Pose pose = samples[0].mPose;
            if ( samples.size() > 1 and at > samples[0].mTime and
                 glm::distance( pose.mPosition, samples[1].mPose.mPosition ) < cJump )
            {
                const f32 share =
                    static_cast<f32>( ( at - samples[0].mTime ) / ( samples[1].mTime - samples[0].mTime ) );
                const Pose& next = samples[1].mPose;
                if ( next.mRotation != pose.mRotation )
                    pose.mRotation =
                        AnglesOf( glm::slerp( QuatOf( pose.mRotation ), QuatOf( next.mRotation ), share ) );
                pose.mPosition = glm::mix( pose.mPosition, next.mPosition, share );
            }
            const bool jumped = glm::distance( transformMaybe->mPosition, pose.mPosition ) >= cJump;
            if ( transformMaybe->mPosition != pose.mPosition )
            {
                transformMaybe->mPosition = pose.mPosition;
                scene.NotifyFieldChanged( replica.mEntity, "transform"_n, "position"_n );
            }
            if ( transformMaybe->mRotation != pose.mRotation )
            {
                transformMaybe->mRotation = pose.mRotation;
                scene.NotifyFieldChanged( replica.mEntity, "transform"_n, "rotation"_n );
            }
            if ( jumped )
            {
                mWorld.PutThere( replica.mEntity );
                replica.mShownAt = pose.mPosition;
            }
        }
        replica.mVelocity = ( transformMaybe->mPosition - replica.mShownAt ) / dt;
        replica.mShownAt = transformMaybe->mPosition;
    }
}

// ---- telling -------------------------------------------------------------------

void NetworkWorld::NoticeChanges()
{
    const Scene& scene = mWorld.GetScene();
    for ( auto& [number, replica] : mReplicas )
    {
        const auto transformMaybe = scene.TryGet<Transform>( replica.mEntity );
        if ( transformMaybe and MovedHere( replica ) )
        {
            const Pose pose{ transformMaybe->mPosition, transformMaybe->mRotation };
            if ( pose != replica.mPose )
            {
                replica.mPose = pose;
                ++replica.mPoseVersion;
            }
            replica.mPoseTime = mTime;
        }
        NoticeShared( replica );
    }
}

void NetworkWorld::NoticeShared( Replica& replica )
{
    const auto instanceMaybe = TryInstance( replica );
    if ( not instanceMaybe )
        return;
    Refresh( replica, *instanceMaybe );
    ScriptRuntime& runtime = mWorld.Get<ScriptRuntime>();
    const LuaTable self = runtime.Self( *instanceMaybe );
    const size_t synced = replica.mNames.mSynced.size();
    vector<string> changed;
    for ( size_t index = 0; index < replica.mShared.size(); ++index )
    {
        if ( not( index < synced ? mServer : MovedHere( replica ) ) )
            continue;
        Shared& shared = replica.mShared[index];
        const string& name = NameOfShared( replica, index );
        expected<string, string> bytesMaybe;
        {
            const OnWire onWire( mOnWire );
            bytesMaybe = runtime.Lua().TryEncode( self.RawGet( name ) );
        }
        const bool tooLong = not bytesMaybe or bytesMaybe->size() > cMostShared;
        if ( tooLong and not shared.mTooLong )
            LogError( "{}: {} in {} does not go to the other machines: {}",
                      Describe( mWorld.GetScene(), replica.mEntity ), name, index < synced ? "synced" : "owned",
                      bytesMaybe ? format( "it takes {} bytes, {} at most - send it as an event", bytesMaybe->size(),
                                           cMostShared )
                                 : bytesMaybe.error() );
        shared.mTooLong = tooLong;
        if ( tooLong or ( shared.mVersion != 0 and shared.mBytes == *bytesMaybe ) )
            continue;
        // What it starts with is no change.
        if ( shared.mVersion != 0 )
            changed.push_back( name );
        shared.mBytes = std::move( *bytesMaybe );
        ++shared.mVersion;
    }
    // Last: a script told may do anything.
    for ( const string& name : changed )
        TellSynced( *instanceMaybe, name );
}

void NetworkWorld::SendAll()
{
    for ( auto& [player, viewer] : mViewers )
        SendTo( player, viewer );
}

OptRef<NetworkWorld::Known> NetworkWorld::TryTell( u32 player, Viewer& viewer, u32 number, Replica& replica )
{
    if ( const auto at = viewer.mKnown.find( number ); at != viewer.mKnown.end() )
        return at->second;
    Known known;
    if ( mServer and not replica.mOfLevel )
    {
        // Told of once its script has started, with what that made of its
        // values. One no prefab makes is told of to no one.
        if ( not replica.mPrefab or IsStarting( replica.mEntity ) or not mWorld.GetScene().Alive( replica.mEntity ) )
            return nullopt;
        NoticeShared( replica );
        known.mSpawned = SendSpawned( player, number, replica );
        known.mPose = replica.mPoseVersion;
        for ( const Shared& shared : replica.mShared )
            known.mValues.push_back( Known::Value{ .mHas = shared.mVersion, .mSent = shared.mVersion } );
    }
    else if ( mServer and replica.mOwner != 0 )
    {
        BinaryWriter writer;
        writer.U8( static_cast<u8>( Word::Owner ) );
        writer.U32( number );
        writer.U32( replica.mOwner );
        known.mSpawned = mSession->Send( player, writer.Take() );
    }
    return viewer.mKnown.emplace( number, std::move( known ) ).first->second;
}

void NetworkWorld::SendTo( u32 player, Viewer& viewer )
{
    // What came is known there; what was sent before the last that came and
    // did not is lost, and due again.
    u32 newest = 0;
    for ( const u32 packet : mSession->TakeStatesCome( player ) )
    {
        newest = max( newest, packet );
        const auto sent = viewer.mOnTheWay.find( packet );
        if ( sent == viewer.mOnTheWay.end() )
            continue;
        for ( const Told& told : sent->second )
        {
            const auto known = viewer.mKnown.find( told.mReplica );
            if ( known == viewer.mKnown.end() )
                continue;
            if ( told.mWhat == 0 )
                known->second.mPose = max( known->second.mPose, told.mVersion );
            else if ( told.mWhat <= known->second.mValues.size() )
            {
                Known::Value& value = known->second.mValues[told.mWhat - 1];
                value.mHas = max( value.mHas, told.mVersion );
            }
        }
        viewer.mOnTheWay.erase( sent );
    }
    while ( not viewer.mOnTheWay.empty() and
            ( viewer.mOnTheWay.begin()->first < newest or viewer.mOnTheWay.size() > 256 ) )
    {
        for ( const Told& told : viewer.mOnTheWay.begin()->second )
            if ( const auto known = viewer.mKnown.find( told.mReplica );
                 known != viewer.mKnown.end() and told.mWhat != 0 and told.mWhat <= known->second.mValues.size() )
                known->second.mValues[told.mWhat - 1].mSentAt = 0;
        viewer.mOnTheWay.erase( viewer.mOnTheWay.begin() );
    }

    string packet;
    vector<Told> packed;
    const auto flush = [&] {
        if ( packet.empty() )
            return;
        if ( const auto numberMaybe = mSession->TrySendState( player, packet ) )
            viewer.mOnTheWay[*numberMaybe] = std::move( packed );
        packet.clear();
        packed.clear();
    };
    const auto pack = [&]( string record, Told told ) {
        if ( packet.size() + record.size() > cMostState )
            flush();
        packet += record;
        packed.push_back( told );
    };

    const f64 patience = 0.1 + mSession->RoundTrip( player ) * 1.5;
    for ( auto& [number, replica] : mReplicas )
    {
        if ( not mServer and not MovedHere( replica ) )
            continue;
        const auto knownMaybe = TryTell( player, viewer, number, replica );
        if ( not knownMaybe )
            continue;
        Known& known = *knownMaybe;
        // A state may overtake the message that says of whom it is.
        if ( not mSession->HasCome( player, known.mSpawned ) )
            continue;
        const bool theirs = mServer and replica.mOwner == player;
        if ( not theirs and known.mPose < replica.mPoseVersion )
        {
            BinaryWriter writer;
            writer.U32( number );
            writer.U8( 0 );
            writer.U32( static_cast<u32>( replica.mPoseTime * 1000.0 + 0.5 ) );
            Write( writer, replica.mPose.mPosition );
            WriteAngles( writer, replica.mPose.mRotation );
            pack( writer.Take(), Told{ .mReplica = number, .mWhat = 0, .mVersion = replica.mPoseVersion } );
        }
        known.mValues.resize( replica.mShared.size() );
        for ( size_t index = 0; index < replica.mShared.size(); ++index )
        {
            const Shared& shared = replica.mShared[index];
            Known::Value& value = known.mValues[index];
            const bool synced = index < replica.mNames.mSynced.size();
            const bool say = mServer ? synced or not theirs : not synced;
            const bool due = value.mSent != shared.mVersion or mTime - value.mSentAt > patience;
            if ( not say or shared.mVersion == 0 or value.mHas >= shared.mVersion or not due )
                continue;
            value.mSent = shared.mVersion;
            value.mSentAt = mTime;
            const u32 what = static_cast<u32>( index ) + 1;
            BinaryWriter writer;
            writer.U32( number );
            writer.U8( static_cast<u8>( what ) );
            writer.U16( static_cast<u16>( shared.mBytes.size() ) );
            writer.Bytes( shared.mBytes );
            pack( writer.Take(), Told{ .mReplica = number, .mWhat = what, .mVersion = shared.mVersion } );
        }
    }
    flush();
}
}
