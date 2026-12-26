#pragma once
#include "bubble/network/network_connection.hpp"
#include "bubble/types/handle.hpp"

namespace bubble
{
struct NetworkPeerTag;
// Another machine we are connected to, for as long as we are.
using NetworkPeerHandle = Handle<NetworkPeerTag>;

// What a server says of itself to those who look for one.
struct ServerInfo
{
    string mName;
    u32 mPlayers = 0;
    u32 mMostPlayers = 0;
};

// This machine's place on the network: a server others connect to, or one
// connection to a server. A connection starts with a question the other side
// has to answer from where it says it is, so nobody takes a place under
// another's address; what is said after is not encrypted.
class NetworkHost
{
public:
    // Seconds a server has to answer in before it is given up on.
    static constexpr f64 cPatience = 5.0;

    enum class EventKind : u8
    {
        // Connected; a client's server, a server's client.
        Joined,
        // Gone, or - to one that was joining - never there: mReason says why.
        Left,
    };
    struct Event
    {
        EventKind mKind = EventKind::Joined;
        NetworkPeerHandle mPeerHandle;
        string mReason;
    };

    // `game`: what both sides have to be, the game and its version.
    NetworkHost( Scope<Datagrams> datagrams, u64 game );
    ~NetworkHost();
    NetworkHost( const NetworkHost& ) = delete;
    NetworkHost& operator=( const NetworkHost& ) = delete;

    // Takes connections from here on, up to that many at once.
    void Accept( u32 mostPeers );
    void SetInfo( ServerInfo info ) { mInfo = std::move( info ); }
    // Asks the server there in; Joined or Left says how it went.
    void Join( const NetworkAddress& address, f64 now );

    // Hears what came and says what is due: every frame, `now` in seconds.
    void Update( f64 now );
    vector<Event> TakeEvents() { return exchange( mEvents, {} ); }

    vector<NetworkPeerHandle> Peers() const { return mPeers.Handles(); }
    OptRef<NetworkConnection> TryPeer( NetworkPeerHandle peerHandle );
    // NetworkConnection::SendState to one that is there.
    u32 SendState( NetworkPeerHandle peerHandle, string_view state, f64 now );
    // Says goodbye with the reason, which the other side is told. No Left
    // comes of it here.
    void Drop( NetworkPeerHandle peerHandle, string_view reason );

private:
    struct Peer
    {
        NetworkAddress mAddress;
        // Known to the two sides alone: what is said without it is not from
        // the other one.
        u64 mToken = 0;
        NetworkConnection mConnection;
    };
    struct Joining
    {
        NetworkAddress mAddress;
        u64 mSalt = 0;
        // The server's question, once it came.
        opt<u64> mTokenMaybe;
        f64 mSince = 0;
        f64 mAskedAt = -1e9;
    };

    u64 TokenFor( const NetworkAddress& address, u64 salt ) const;
    void Heard( const Datagram& datagram, f64 now );
    void HeardHello( const NetworkAddress& from, u64 salt, bool ours );
    void HeardAnswer( const NetworkAddress& from, u64 salt, u64 token, f64 now );
    void Connect( const NetworkAddress& address, u64 token, f64 now );
    void Refuse( const NetworkAddress& to, u64 salt, string_view reason );
    NetworkConnection::Out OutTo( const NetworkAddress& address, u64 token );

    Scope<Datagrams> mDatagrams;
    u64 mGame = 0;
    // What the questions are made of, this run's own.
    array<u64, 2> mSecret{};
    bool mAccepting = false;
    u32 mMostPeers = 0;
    ServerInfo mInfo;
    opt<Joining> mJoiningMaybe;
    SlotMap<Peer, NetworkPeerTag> mPeers;
    // Of those who left: a late datagram of theirs brings no one back.
    deque<u64> mGone;
    vector<Event> mEvents;
};

// The servers of a game on the local network, by asking everyone on it.
class ServerSearch
{
public:
    struct Found
    {
        NetworkAddress mAddress;
        ServerInfo mInfo;
        // Which run of a server it is: one that hears us at two addresses is
        // one.
        u64 mRun = 0;
        f64 mHeardAt = 0;
    };

    // `port`: where the game's servers listen.
    ServerSearch( Scope<Datagrams> datagrams, u64 game, u16 port );

    void Update( f64 now );
    // Those heard from lately, by address.
    span<const Found> Servers() const { return mFound; }

private:
    Scope<Datagrams> mDatagrams;
    u64 mGame = 0;
    u16 mPort = 0;
    f64 mAskedAt = -1e9;
    vector<Found> mFound;
};
}
