#include "bubble/network/network_session.hpp"
#include "bubble/core/log.hpp"
#include "bubble/data/binary.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/thread.hpp"

namespace bubble
{
namespace
{
enum class Say : u8
{
    // The server to one who joined: its number.
    Welcome,
    // The server: the level's number and id.
    Level,
    // The server: everyone's number and ping.
    Players,
    // A client: its world of the level of that number runs.
    InLevel,
    // Either way: the rest is the worlds'.
    World,
};

// FNV-1a: the same on every machine, as std::hash need not be.
u64 HashOf( string_view text )
{
    u64 hash = 0xcbf29ce484222325ull;
    for ( const char c : text )
        hash = ( hash ^ static_cast<u8>( c ) ) * 0x100000001b3ull;
    return hash;
}

BinaryWriter Begin( Say say )
{
    BinaryWriter writer;
    writer.U8( static_cast<u8>( say ) );
    return writer;
}

f64 SteadySeconds()
{
    return chrono::duration<f64>( chrono::steady_clock::now().time_since_epoch() ).count();
}

// How often everyone hears who plays, and after how long unasked a search
// ends.
constexpr f64 cTellPlayers = 1.0;
constexpr f64 cSearchUnasked = 3.0;
}

NetworkSession::NetworkSession( NetworkSessionOptions options )
    : mOptions( std::move( options ) ),
      mGame( HashOf( mOptions.mGame ) )
{
    if ( not mOptions.mClock )
        mOptions.mClock = &SteadySeconds;
}

NetworkSession::~NetworkSession()
{
    Leave();
}

expected<void, string> NetworkSession::TryHost( const ServerOptions& options )
{
    if ( not IsServer() )
        Leave();
    auto datagramsMaybe =
        mOptions.mOpen( UdpOptions{ .mPort = options.mPort, .mThisMachine = false, .mBroadcast = false } );
    if ( not datagramsMaybe )
    {
        mError = datagramsMaybe.error();
        return unexpected( mError );
    }
    Leave();
    mHost = CreateScope<NetworkHost>( std::move( *datagramsMaybe ), mGame );
    mServer = options;
    mHost->Accept( options.mMostPlayers - ( options.mDedicated ? 0 : 1 ) );
    mStatus = NetworkStatus::Hosting;
    mLocalPlayer = options.mDedicated ? cServer : cHost;
    LogInfo( "network: \"{}\" listens at port {}, {} players at most", options.mName, options.mPort,
             options.mMostPlayers );
    return {};
}

void NetworkSession::Join( string_view address )
{
    Leave();
    const auto addressMaybe = NetworkAddress::TryResolve( address, cDefaultPort );
    if ( not addressMaybe )
    {
        mError = addressMaybe.error();
        return;
    }
    auto datagramsMaybe = mOptions.mOpen( UdpOptions{} );
    if ( not datagramsMaybe )
    {
        mError = datagramsMaybe.error();
        return;
    }
    mHost = CreateScope<NetworkHost>( std::move( *datagramsMaybe ), mGame );
    mHost->Join( *addressMaybe, Now() );
    mStatus = NetworkStatus::Joining;
    // The one played now is this machine's own, whatever its number is.
    mServersWorld = false;
}

void NetworkSession::Leave()
{
    if ( mHost )
        for ( const Remote& remote : mRemotes )
            mHost->Drop( remote.mPeerHandle,
                         mStatus == NetworkStatus::Hosting ? "the server closed" : "the player left" );
    if ( mStatus == NetworkStatus::Hosting )
        for ( const Remote& remote : mRemotes )
            if ( remote.mLevel == mLevel )
                mChanges.push_back( Change{ .mPlayer = remote.mId, .mJoined = false } );
    End( {} );
}

void NetworkSession::End( string error )
{
    mLocalPlayer = cHost;
    mHost.reset();
    mStatus = NetworkStatus::Offline;
    mError = std::move( error );
    mRemotes.clear();
    mMessages.clear();
    mStates.clear();
    mTold.clear();
    mServersLevel = 0;
}

vector<NetworkSession::Player> NetworkSession::Players() const
{
    if ( mStatus == NetworkStatus::Joined )
        return mTold;
    vector<Player> players;
    if ( mLocalPlayer != cServer )
        players.push_back( Player{ .mId = mLocalPlayer } );
    for ( const Remote& remote : mRemotes )
        if ( remote.mLevel == mLevel and mStatus == NetworkStatus::Hosting )
            players.push_back(
                Player{ .mId = remote.mId, .mPing = static_cast<u32>( RoundTrip( remote.mId ) * 1000.0 + 0.5 ) } );
    return players;
}

span<const ServerSearch::Found> NetworkSession::Search()
{
    mSearchAskedAt = Now();
    if ( not mSearch )
    {
        auto datagramsMaybe = mOptions.mOpen( UdpOptions{ .mPort = 0, .mThisMachine = false, .mBroadcast = true } );
        if ( not datagramsMaybe )
        {
            mError = datagramsMaybe.error();
            return {};
        }
        mSearch = CreateScope<ServerSearch>( std::move( *datagramsMaybe ), mGame, cDefaultPort );
    }
    return mSearch->Servers();
}

OptRef<const NetworkSession::Remote> NetworkSession::TryRemote( u32 player ) const
{
    const auto found = ranges::find( mRemotes, player, &Remote::mId );
    if ( found == mRemotes.end() )
        return nullopt;
    return *found;
}

OptRef<NetworkConnection> NetworkSession::TryConnection( u32 player ) const
{
    const auto remoteMaybe = TryRemote( player );
    if ( not remoteMaybe )
        return nullopt;
    return mHost->TryPeer( remoteMaybe->mPeerHandle );
}

void NetworkSession::TellLevel( const Remote& remote )
{
    if ( mLevel == 0 )
        return;
    BinaryWriter writer = Begin( Say::Level );
    writer.U32( mLevel );
    writer.U64( mLevelId.mHigh );
    writer.U64( mLevelId.mLow );
    mHost->TryPeer( remote.mPeerHandle )->Send( writer.Take() );
}

void NetworkSession::TellPlayers()
{
    mToldAt = Now();
    const vector<Player> players = Players();
    BinaryWriter writer = Begin( Say::Players );
    writer.U32( static_cast<u32>( players.size() ) );
    for ( const Player& player : players )
    {
        writer.U32( player.mId );
        writer.U32( player.mPing );
    }
    const string told = writer.Take();
    for ( const Remote& remote : mRemotes )
        if ( remote.mLevel == mLevel )
            mHost->TryPeer( remote.mPeerHandle )->Send( told );
}

void NetworkSession::PeerJoined( NetworkPeerHandle peerHandle )
{
    if ( mStatus == NetworkStatus::Joining )
    {
        // Joined once the server says which player this is.
        mRemotes.push_back( Remote{ .mId = cServer, .mPeerHandle = peerHandle } );
        return;
    }
    const Remote remote{ .mId = mNextPlayer++, .mPeerHandle = peerHandle };
    mRemotes.push_back( remote );
    LogInfo( "network: player {} connected", remote.mId );
    BinaryWriter writer = Begin( Say::Welcome );
    writer.U32( remote.mId );
    mHost->TryPeer( peerHandle )->Send( writer.Take() );
    TellLevel( remote );
}

void NetworkSession::PeerLeft( NetworkPeerHandle peerHandle, const string& reason )
{
    if ( mStatus != NetworkStatus::Hosting )
    {
        LogInfo( "network: {}", reason );
        End( reason );
        return;
    }
    const auto found = ranges::find( mRemotes, peerHandle, &Remote::mPeerHandle );
    if ( found == mRemotes.end() )
        return;
    LogInfo( "network: player {} left: {}", found->mId, reason );
    if ( found->mLevel == mLevel )
        mChanges.push_back( Change{ .mPlayer = found->mId, .mJoined = false } );
    mRemotes.erase( found );
    TellPlayers();
}

void NetworkSession::ComeIn( Remote& remote )
{
    remote.mEarly = false;
    remote.mLevel = mLevel;
    mChanges.push_back( Change{ .mPlayer = remote.mId, .mJoined = true } );
    TellPlayers();
}

void NetworkSession::Heard( Remote& remote, string message )
{
    BinaryReader reader( message );
    const auto sayMaybe = reader.TryU8();
    if ( not sayMaybe )
        return;
    if ( mStatus != NetworkStatus::Hosting )
    {
        HeardAsClient( message );
        return;
    }
    if ( *sayMaybe == static_cast<u8>( Say::InLevel ) )
    {
        // Of a level before, when it changed meanwhile: it will say so anew.
        const auto levelMaybe = reader.TryU32();
        if ( not levelMaybe or *levelMaybe != mLevel or remote.mLevel == mLevel )
            return;
        remote.mEarly = true;
        if ( mEntered )
            ComeIn( remote );
    }
    // One not in the level speaks of what is not there any more.
    else if ( *sayMaybe == static_cast<u8>( Say::World ) and remote.mLevel == mLevel )
        mMessages.push_back( Message{ .mFrom = remote.mId, .mBytes = message.substr( 1 ) } );
}

void NetworkSession::HeardAsClient( string_view message )
{
    BinaryReader reader( message );
    switch ( static_cast<Say>( *reader.TryU8() ) )
    {
        case Say::Welcome:
            if ( const auto playerMaybe = reader.TryU32() )
            {
                mLocalPlayer = *playerMaybe;
                mStatus = NetworkStatus::Joined;
                LogInfo( "network: joined as player {}", mLocalPlayer );
            }
            break;
        case Say::Level:
        {
            const auto levelMaybe = reader.TryU32();
            const auto highMaybe = reader.TryU64();
            const auto lowMaybe = reader.TryU64();
            if ( lowMaybe )
            {
                mServersLevel = *levelMaybe;
                mServersLevelId = AssetId{ .mHigh = *highMaybe, .mLow = *lowMaybe };
            }
            break;
        }
        case Say::Players:
        {
            vector<Player> told;
            const u32 count = reader.TryU32().value_or( 0 );
            for ( u32 i = 0; i < count; ++i )
            {
                const auto idMaybe = reader.TryU32();
                const auto pingMaybe = reader.TryU32();
                if ( not pingMaybe )
                    return;
                told.push_back( Player{ .mId = *idMaybe, .mPing = *pingMaybe } );
            }
            mTold = std::move( told );
            break;
        }
        case Say::World:
            if ( mEntered and mServersWorld and mLevel == mServersLevel )
                mMessages.push_back( Message{ .mFrom = cServer, .mBytes = string( message.substr( 1 ) ) } );
            break;
        case Say::InLevel: break;
    }
}

void NetworkSession::Update()
{
    const f64 now = Now();
    if ( mSearch )
    {
        mSearch->Update( now );
        if ( now - mSearchAskedAt > cSearchUnasked )
            mSearch.reset();
    }
    if ( not mHost )
        return;
    if ( mStatus == NetworkStatus::Hosting )
        mHost->SetInfo( ServerInfo{ .mName = mServer.mName,
                                    .mPlayers = static_cast<u32>( mRemotes.size() ) + ( mServer.mDedicated ? 0u : 1u ),
                                    .mMostPlayers = mServer.mMostPlayers } );
    mHost->Update( now );
    for ( Remote& remote : mRemotes )
        if ( const auto connectionMaybe = mHost->TryPeer( remote.mPeerHandle ) )
        {
            while ( auto messageMaybe = connectionMaybe->TryTakeMessage() )
                Heard( remote, std::move( *messageMaybe ) );
            while ( auto stateMaybe = connectionMaybe->TryTakeState() )
                // Its first byte says of which level it is: one sent before
                // the level changed may come after.
                if ( not stateMaybe->empty() and static_cast<u8>( stateMaybe->front() ) == ( mLevel & 0xff ) and
                     mEntered )
                    mStates.push_back( Message{ .mFrom = remote.mId, .mBytes = stateMaybe->substr( 1 ) } );
        }
    for ( const NetworkHost::Event& event : mHost->TakeEvents() )
    {
        if ( event.mKind == NetworkHost::EventKind::Joined )
            PeerJoined( event.mPeerHandle );
        else
            PeerLeft( event.mPeerHandle, event.mReason );
        // That was a client's server.
        if ( not mHost )
            return;
    }
    if ( mStatus == NetworkStatus::Hosting and now - mToldAt >= cTellPlayers )
        TellPlayers();
}

u32 NetworkSession::BeginLevel( const AssetId& levelId )
{
    mEntered = false;
    mLevelId = levelId;
    mMessages.clear();
    mStates.clear();
    mChanges.clear();
    if ( not IsServer() )
    {
        // Another level than the server's is one this machine is alone in,
        // on its way to the server's.
        mServersWorld = mStatus == NetworkStatus::Joined and mServersLevel != 0 and levelId == mServersLevelId;
        mLevel = mServersWorld ? mServersLevel : 0;
        return mLevel;
    }
    mServersWorld = false;
    mLocalPlayer = mStatus == NetworkStatus::Hosting and mServer.mDedicated ? cServer : cHost;
    ++mLevel;
    for ( Remote& remote : mRemotes )
    {
        remote.mLevel = 0;
        remote.mEarly = false;
        TellLevel( remote );
    }
    return mLevel;
}

void NetworkSession::EnterLevel()
{
    mEntered = true;
    for ( Remote& remote : mRemotes )
        if ( remote.mEarly )
            ComeIn( remote );
    if ( mStatus != NetworkStatus::Joined or not mServersWorld )
        return;
    BinaryWriter writer = Begin( Say::InLevel );
    writer.U32( mLevel );
    if ( const auto serverMaybe = TryConnection( cServer ) )
        serverMaybe->Send( writer.Take() );
}

opt<AssetId> NetworkSession::TryOtherLevel( u32 level ) const
{
    if ( mStatus != NetworkStatus::Joined or mServersLevel == 0 or ( mServersWorld and mServersLevel == level ) )
        return nullopt;
    return mServersLevelId;
}

vector<u32> NetworkSession::ClientsInLevel() const
{
    vector<u32> players;
    if ( mStatus == NetworkStatus::Hosting )
        for ( const Remote& remote : mRemotes )
            if ( remote.mLevel == mLevel )
                players.push_back( remote.mId );
    return players;
}

u64 NetworkSession::Send( u32 player, string_view message )
{
    const auto connectionMaybe = TryConnection( player );
    if ( not connectionMaybe )
        return 0;
    BinaryWriter writer = Begin( Say::World );
    writer.Bytes( message );
    return connectionMaybe->Send( writer.Take() );
}

bool NetworkSession::HasCome( u32 player, u64 message ) const
{
    const auto connectionMaybe = TryConnection( player );
    return connectionMaybe and connectionMaybe->HasCome( message );
}

opt<u32> NetworkSession::TrySendState( u32 player, string_view state )
{
    const auto remoteMaybe = TryRemote( player );
    if ( not remoteMaybe or not mHost->TryPeer( remoteMaybe->mPeerHandle ) )
        return nullopt;
    BinaryWriter writer;
    writer.U8( static_cast<u8>( mLevel & 0xff ) );
    writer.Bytes( state );
    return mHost->SendState( remoteMaybe->mPeerHandle, writer.Take(), Now() );
}

vector<u32> NetworkSession::TakeStatesCome( u32 player )
{
    const auto connectionMaybe = TryConnection( player );
    return connectionMaybe ? connectionMaybe->TakeStatesCome() : vector<u32>();
}

f64 NetworkSession::RoundTrip( u32 player ) const
{
    const auto connectionMaybe = TryConnection( player );
    return connectionMaybe ? connectionMaybe->RoundTrip() : 0;
}
}
