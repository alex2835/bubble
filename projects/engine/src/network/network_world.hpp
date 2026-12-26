#pragma once
#include "bubble/network/network_module.hpp"
#include "bubble/scripts/entity_names.hpp"
#include "bubble/scripts/script_module.hpp"
#include "bubble/types/matrix.hpp"
#include "bubble/world/transform.hpp"

namespace bubble
{
class BinaryReader;
class World;

// One world's part in a session: which of its entities the other machines
// have too, what they were last told of each, and where those moved
// elsewhere are shown. A service of the world for the script API.
//
// What stands - where an entity is, a synced value - goes as state: thirty
// times a second whatever a machine is not known to have yet, so nothing is
// sent for what does not change and nothing lost is missed. What happens -
// an entity come or gone, an event - goes as messages, in order.
class NetworkWorld final : public Module, public EntityNames
{
public:
    NetworkWorld( World& world, Ref<NetworkSession> session );

    NetworkSession& Session() { return *mSession; }
    // For this world, whatever became of the session since it began.
    bool IsServer() const { return mServer; }
    u32 LocalPlayer() const { return mPlayer; }
    // Whether this machine moves it.
    bool IsMine( Entity entity ) const;
    // Meters a second, as it moves here.
    vec3 VelocityOf( Entity entity ) const;

    // An event with its arguments: from a client to the server; from the
    // server to a player, to every machine with its own. A LuaError when an
    // argument cannot be sent, or it is not this machine's to send.
    void ToServer( const string& name, const LuaRest& args );
    void ToAll( const string& name, const LuaRest& args );
    void ToPlayer( u32 player, const string& name, const LuaRest& args );
    // The runtime's event that one of that name is heard as.
    static string EventOf( const string& name ) { return "network:" + name; }

    // An instance made and not started: what came for its self is laid on.
    void Starting( Entity entity, ScriptInstanceHandle instanceHandle );

    opt<string> TryNameOf( Entity entity ) const override;
    Entity Find( string_view name ) const override;

    void Restoring( OptRef<const ModuleSnapshot> snapshotMaybe ) override;

private:
    struct Pose
    {
        vec3 mPosition{ 0.0f };
        vec3 mRotation{ 0.0f };

        friend bool operator==( const Pose&, const Pose& ) = default;
    };
    struct Sample
    {
        f64 mTime = 0;
        Pose mPose;
    };
    // A value of synced or owned as bytes; version 0 is none yet.
    struct Shared
    {
        string mBytes;
        u32 mVersion = 0;
        bool mTooLong = false;
    };
    struct Replica
    {
        Entity mEntity;
        u32 mOwner = 0;
        // Of the level file, which every machine has; else the prefab.
        bool mOfLevel = false;
        AssetId mPrefab;
        // The newest known, on its owner's clock; 0 is where it began.
        Pose mPose;
        f64 mPoseTime = 0;
        u32 mPoseVersion = 0;
        ScriptRuntime::SharedNames mNames;
        // Those synced, then those owned.
        vector<Shared> mShared;
        // Moved elsewhere: what is still to be shown.
        deque<Sample> mSamples;
        vec3 mShownAt{ 0.0f };
        vec3 mVelocity{ 0.0f };
        // Its rigid_body or character_controller is made kinematic while
        // another machine moves it.
        bool mHeld = false;
    };
    // What another machine is known to have of a replica.
    struct Known
    {
        u64 mSpawned = 0;
        u32 mPose = 0;
        struct Value
        {
            u32 mHas = 0;
            u32 mSent = 0;
            f64 mSentAt = 0;
        };
        vector<Value> mValues;
    };
    struct Told
    {
        u32 mReplica = 0;
        // 0: the pose; n: the value n - 1.
        u32 mWhat = 0;
        u32 mVersion = 0;
    };
    // A machine states go to: a server's client, a client's server.
    struct Viewer
    {
        map<u32, Known> mKnown;
        // By packet, until it is known to have come or not.
        map<u32, vector<Told>> mOnTheWay;
    };
    // The clock of a machine whose entities are shown here, as far behind
    // as they are.
    struct Playhead
    {
        f64 mAt = 0;
        f64 mNewest = -1;
    };
    struct Happened
    {
        u32 mFrom = 0;
        string mName;
        string mArgs;
    };

    void NumberLevel( Entity entity );
    void Added( Entity entity );
    void Removed( Entity entity );
    void OwnerChanged( Entity entity );
    void SetOwner( Replica& replica, u32 owner );
    void HoldBody( Replica& replica );
    Replica& Register( u32 number, Entity entity );
    bool MovedHere( const Replica& replica ) const { return IsMovedHere( replica.mOwner ); }
    bool IsMovedHere( u32 owner ) const { return owner == mPlayer or ( owner == 0 and mServer ); }

    void Step( f32 dt );
    void ClientsChange();
    // What came, in its order; an event waits for the scripts of those
    // spawned before it.
    void HearAll();
    bool IsStarting( Entity entity ) const;
    void Hear( const NetworkSession::Message& message );
    void HearSpawned( BinaryReader& reader );
    void HearState( const NetworkSession::Message& message );
    void TakeShared( Replica& replica, size_t index, string_view bytes );
    void Lay( const LuaTable& self, const Replica& replica, size_t index );
    opt<ScriptInstanceHandle> TryInstance( const Replica& replica ) const;
    // Its script's names, looked at again: the file may have changed.
    void Refresh( Replica& replica, ScriptInstanceHandle instanceHandle );
    const string& NameOfShared( const Replica& replica, size_t index ) const;
    void TellSynced( ScriptInstanceHandle instanceHandle, const string& name );
    void Deliver( const Happened& happened );
    void TellScripts( Name callback, u32 player );

    void MoveOthers( f32 dt );
    void PushSample( Replica& replica, f64 time, const Pose& pose );
    void NoticeChanges();
    void NoticeShared( Replica& replica );
    void SendAll();
    void SendTo( u32 player, Viewer& viewer );
    // What `viewer` has of a replica, told of it now if it was not; nothing
    // while there is nothing to tell yet: its script has not started.
    OptRef<Known> TryTell( u32 player, Viewer& viewer, u32 number, Replica& replica );
    void SendEvents();
    u64 SendSpawned( u32 player, u32 number, const Replica& replica );

    string Encoded( const LuaRest& args, const string& name );
    static string EventMessage( const string& name, string_view args );

    World& mWorld;
    Ref<NetworkSession> mSession;
    bool mServer = true;
    u32 mPlayer = 0;
    u32 mLevel = 0;
    bool mEntered = false;
    opt<AssetId> mAskedMaybe;
    f64 mTime = 0;

    // By number, the same on every machine: the level's in the order of its
    // tree, then those spawned.
    map<u32, Replica> mReplicas;
    hmap<Entity, u32> mNumbers;
    u32 mNextNumber = 1;
    vector<u32> mGoneOfLevel;
    map<u32, Viewer> mViewers;
    hmap<u32, Playhead> mPlayheads;
    vector<Happened> mHere;
    // For clients, sent with the next step: after what they are not yet told
    // of, or an event about one just spawned would name nobody there.
    struct Outgoing
    {
        vector<u32> mPlayers;
        string mMessage;
    };
    vector<Outgoing> mOutgoing;
    deque<NetworkSession::Message> mIncoming;
    // Spawned by the server's word, their scripts perhaps not started yet.
    vector<Entity> mJustSpawned;
    // Players gone whose entities go with the next step, once the scripts
    // have heard of it.
    vector<u32> mLeft;
    // While bytes for another machine are written or read.
    mutable bool mOnWire = false;
};
}
