#pragma once
#include "bubble/assets/asset_id.hpp"
#include "bubble/network/network_host.hpp"
#include "bubble/types/function.hpp"

namespace bubble
{
// Where a game's servers listen when nothing else is said.
inline constexpr u16 cDefaultPort = 28700;

struct NetworkSessionOptions
{
    // What both sides have to be: the game's name and version.
    string mGame;
    // The network itself: another one for tests.
    function<expected<Scope<Datagrams>, string>( const UdpOptions& )> mOpen = &TryOpenUdp;
    // Seconds since whenever; the system's steady clock when none is given.
    function<f64()> mClock = {};
};

struct ServerOptions
{
    string mName;
    u16 mPort = cDefaultPort;
    u32 mMostPlayers = 8;
    // A server nobody plays at: it has no player of its own.
    bool mDedicated = false;
};

enum class NetworkStatus : u8
{
    Offline,
    Hosting,
    Joining,
    Joined,
};

// Who plays together: one a process, lasting through levels. Offline it is a
// server with one player, this machine's, so a game is written once. As a
// server it tells those who joined which level is played and when it changes;
// what is in the level the world's network module sends through it.
//
// Players are numbers: 1 is who plays at the server itself, the next come as
// they join and a number is not given twice; 0 is the server as such.
class NetworkSession
{
public:
    static constexpr u32 cServer = 0;
    static constexpr u32 cHost = 1;

    // One player as the server last told of them.
    struct Player
    {
        u32 mId = 0;
        // Milliseconds there and back.
        u32 mPing = 0;
    };
    struct Message
    {
        u32 mFrom = 0;
        string mBytes;
    };

    explicit NetworkSession( NetworkSessionOptions options );
    ~NetworkSession();
    NetworkSession( const NetworkSession& ) = delete;
    NetworkSession& operator=( const NetworkSession& ) = delete;

    // The level played now stays; those who join come into it.
    expected<void, string> TryHost( const ServerOptions& options );
    // Status Joining, then Joined or - Error saying why - Offline.
    void Join( string_view address );
    void Leave();

    NetworkStatus Status() const { return mStatus; }
    // Why the last join failed or the last connection ended; empty when
    // nothing went wrong.
    const string& Error() const { return mError; }
    bool IsServer() const { return mStatus == NetworkStatus::Offline or mStatus == NetworkStatus::Hosting; }
    // This machine's player: 0 at a dedicated server.
    u32 LocalPlayer() const { return mLocalPlayer; }
    // Those in the level, this machine's too, by number.
    vector<Player> Players() const;

    // Servers of the game on the local network. Looks for them while it is
    // asked, every frame or so; empty at first.
    span<const ServerSearch::Found> Search();

    // Hears and says what is due: every frame, a level loading or not.
    void Update();

    // ---- for the world played, through its network module --------------------

    // A world of that level begins. Its number: of the levels played one
    // after another, the same on every machine.
    u32 BeginLevel( const AssetId& levelId );
    // It runs from here on: a client says so to the server, which then tells
    // it what is there.
    void EnterLevel();
    // The level a client's server plays, when it is not the one of that
    // number.
    opt<AssetId> TryOtherLevel( u32 level ) const;

    // The server's: the clients in the level, and who came in or left it
    // since the last call.
    vector<u32> ClientsInLevel() const;
    struct Change
    {
        u32 mPlayer = 0;
        bool mJoined = false;
    };
    vector<Change> TakeChanges() { return exchange( mChanges, {} ); }

    // To a client in the level, or from one to cServer. A message's number,
    // for HasCome; 0 to one that is gone.
    u64 Send( u32 player, string_view message );
    bool HasCome( u32 player, u64 message ) const;
    opt<u32> TrySendState( u32 player, string_view state );
    vector<u32> TakeStatesCome( u32 player );
    f64 RoundTrip( u32 player ) const;
    // What came for this level, from those in it.
    vector<Message> TakeMessages() { return exchange( mMessages, {} ); }
    vector<Message> TakeStates() { return exchange( mStates, {} ); }

    f64 Now() const { return mOptions.mClock(); }

private:
    struct Remote
    {
        u32 mId = 0;
        NetworkPeerHandle mPeerHandle;
        // The number of the level it is in; 0 while it is in none of ours.
        u32 mLevel = 0;
        // It is there and the world here does not run yet.
        bool mEarly = false;
    };

    OptRef<const Remote> TryRemote( u32 player ) const;
    OptRef<NetworkConnection> TryConnection( u32 player ) const;
    void TellLevel( const Remote& remote );
    void TellPlayers();
    void PeerJoined( NetworkPeerHandle peerHandle );
    void PeerLeft( NetworkPeerHandle peerHandle, const string& reason );
    void ComeIn( Remote& remote );
    void Heard( Remote& remote, string message );
    void HeardAsClient( string_view message );
    // Offline from here on, for that reason.
    void End( string error );

    NetworkSessionOptions mOptions;
    u64 mGame = 0;
    NetworkStatus mStatus = NetworkStatus::Offline;
    string mError;
    Scope<NetworkHost> mHost;
    ServerOptions mServer;
    u32 mLocalPlayer = cHost;
    u32 mNextPlayer = cHost + 1;
    // The server's clients; a client's server, as cServer.
    vector<Remote> mRemotes;
    vector<Change> mChanges;
    vector<Message> mMessages;
    vector<Message> mStates;
    // The world here: its level's number, and whether it runs.
    u32 mLevel = 0;
    AssetId mLevelId;
    bool mEntered = false;
    // Whether it is a client's copy of its server's world.
    bool mServersWorld = false;
    // A client's: what the server plays.
    u32 mServersLevel = 0;
    AssetId mServersLevelId;
    // As the server told of them, and when it last did.
    vector<Player> mTold;
    f64 mToldAt = -1e9;
    Scope<ServerSearch> mSearch;
    f64 mSearchAskedAt = 0;
};
}
