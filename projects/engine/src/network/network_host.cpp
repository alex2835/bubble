#include "bubble/network/network_host.hpp"
#include "bubble/data/binary.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/random.hpp"

namespace bubble
{
namespace
{
// Leads every datagram: anything else that comes to our port is let by.
// The last digit goes up when what follows changes.
constexpr u32 cMark = 0x42424c31;

enum class Kind : u8
{
    // A client asks to be let in: its game, a number it made up.
    Hello,
    // The server's question: that number, and one it can make again.
    Question,
    // The client's answer: its game and both numbers. The second is the
    // connection's token from here on.
    Answer,
    Accepted,
    Refused,
    // The rest between two that are connected.
    Packet,
    Bye,
    // Servers of the game looked for, and one's word of itself.
    Search,
    Found,
};

constexpr f64 cAskAgain = 0.25;
constexpr size_t cLongestReason = 200;
constexpr size_t cLongestName = 64;
constexpr size_t cGoneKept = 64;

u64 Mixed( u64 value )
{
    value = ( value ^ ( value >> 30 ) ) * 0xbf58476d1ce4e5b9ull;
    value = ( value ^ ( value >> 27 ) ) * 0x94d049bb133111ebull;
    return value ^ ( value >> 31 );
}

u64 MadeUp()
{
    random_device entropy;
    return u64{ entropy() } << 32 | u64{ entropy() };
}

BinaryWriter Begin( Kind kind )
{
    BinaryWriter writer;
    writer.U32( cMark );
    writer.U8( static_cast<u8>( kind ) );
    return writer;
}
}

NetworkHost::NetworkHost( Scope<Datagrams> datagrams, u64 game )
    : mDatagrams( std::move( datagrams ) ),
      mGame( game ),
      mSecret{ MadeUp(), MadeUp() }
{
}

NetworkHost::~NetworkHost()
{
    for ( const NetworkPeerHandle peerHandle : mPeers.Handles() )
        Drop( peerHandle, "" );
}

void NetworkHost::Accept( u32 mostPeers )
{
    mAccepting = true;
    mMostPeers = mostPeers;
}

void NetworkHost::Join( const NetworkAddress& address, f64 now )
{
    mJoiningMaybe = Joining{ .mAddress = address, .mSalt = MadeUp(), .mTokenMaybe = nullopt, .mSince = now };
}

OptRef<NetworkConnection> NetworkHost::TryPeer( NetworkPeerHandle peerHandle )
{
    const auto peerMaybe = mPeers.TryGet( peerHandle );
    if ( not peerMaybe )
        return nullopt;
    return peerMaybe->mConnection;
}

NetworkConnection::Out NetworkHost::OutTo( const NetworkAddress& address, u64 token )
{
    return [this, address, token]( string_view packet ) {
        BinaryWriter writer = Begin( Kind::Packet );
        writer.U64( token );
        writer.Bytes( packet );
        mDatagrams->Send( address, writer.Take() );
    };
}

u32 NetworkHost::SendState( NetworkPeerHandle peerHandle, string_view state, f64 now )
{
    const auto peerMaybe = mPeers.TryGet( peerHandle );
    if ( not peerMaybe )
        throw logic_error( "NetworkHost::SendState to one that is gone" );
    return peerMaybe->mConnection.SendState( state, now, OutTo( peerMaybe->mAddress, peerMaybe->mToken ) );
}

void NetworkHost::Drop( NetworkPeerHandle peerHandle, string_view reason )
{
    const auto peerMaybe = mPeers.TryGet( peerHandle );
    if ( not peerMaybe )
        return;
    BinaryWriter writer = Begin( Kind::Bye );
    writer.U64( peerMaybe->mToken );
    writer.Text( reason.substr( 0, cLongestReason ) );
    const string bye = writer.Take();
    // Nobody says it came, so it is said more than once; the silence after
    // tells the rest.
    for ( u32 i = 0; i < 3; ++i )
        mDatagrams->Send( peerMaybe->mAddress, bye );
    mGone.push_back( peerMaybe->mToken );
    if ( mGone.size() > cGoneKept )
        mGone.pop_front();
    mPeers.Remove( peerHandle );
}

// Made of the address, so that nothing is kept of those who only asked: an
// answer proves that what we send there is read there.
u64 NetworkHost::TokenFor( const NetworkAddress& address, u64 salt ) const
{
    u64 token = Mixed( mSecret[0] ^ ( u64{ address.mHost } << 16 | address.mPort ) );
    token = Mixed( token ^ salt );
    return Mixed( token ^ mSecret[1] );
}

void NetworkHost::Refuse( const NetworkAddress& to, u64 salt, string_view reason )
{
    BinaryWriter writer = Begin( Kind::Refused );
    writer.U64( salt );
    writer.Text( reason );
    mDatagrams->Send( to, writer.Take() );
}

void NetworkHost::HeardHello( const NetworkAddress& from, u64 salt, bool ours )
{
    if ( not ours )
    {
        Refuse( from, salt, "the server runs another game, or another version of it" );
        return;
    }
    BinaryWriter writer = Begin( Kind::Question );
    writer.U64( salt );
    writer.U64( TokenFor( from, salt ) );
    mDatagrams->Send( from, writer.Take() );
}

void NetworkHost::Connect( const NetworkAddress& address, u64 token, f64 now )
{
    const NetworkPeerHandle peerHandle =
        mPeers.Add( Peer{ .mAddress = address, .mToken = token, .mConnection = NetworkConnection( now ) } );
    mEvents.push_back( Event{ .mKind = EventKind::Joined, .mPeerHandle = peerHandle, .mReason = {} } );
}

void NetworkHost::HeardAnswer( const NetworkAddress& from, u64 salt, u64 token, f64 now )
{
    if ( token != TokenFor( from, salt ) or ranges::find( mGone, token ) != mGone.end() )
        return;
    const auto known = [&]( NetworkPeerHandle peerHandle ) { return mPeers.TryGet( peerHandle )->mToken == token; };
    // The answer comes again when our word that it is in was lost.
    if ( not ranges::any_of( mPeers.Handles(), known ) )
    {
        if ( mPeers.Size() >= mMostPeers )
        {
            Refuse( from, salt, "the server is full" );
            return;
        }
        Connect( from, token, now );
    }
    BinaryWriter writer = Begin( Kind::Accepted );
    writer.U64( salt );
    mDatagrams->Send( from, writer.Take() );
}

void NetworkHost::Heard( const Datagram& datagram, f64 now )
{
    BinaryReader reader( datagram.mBytes );
    const auto markMaybe = reader.TryU32();
    const auto kindMaybe = reader.TryU8();
    if ( not markMaybe or *markMaybe != cMark or not kindMaybe )
        return;
    const auto fromServer = [&]( u64 salt ) {
        return mJoiningMaybe and mJoiningMaybe->mAddress == datagram.mFrom and mJoiningMaybe->mSalt == salt;
    };
    const auto tryPeerOf = [&]( u64 token ) -> opt<NetworkPeerHandle> {
        for ( const NetworkPeerHandle peerHandle : mPeers.Handles() )
            if ( const auto peerMaybe = mPeers.TryGet( peerHandle );
                 peerMaybe->mToken == token and peerMaybe->mAddress == datagram.mFrom )
                return peerHandle;
        return nullopt;
    };
    switch ( static_cast<Kind>( *kindMaybe ) )
    {
        case Kind::Hello:
        {
            const auto gameMaybe = reader.TryU64();
            const auto saltMaybe = reader.TryU64();
            if ( mAccepting and gameMaybe and saltMaybe )
                HeardHello( datagram.mFrom, *saltMaybe, *gameMaybe == mGame );
            break;
        }
        case Kind::Question:
        {
            const auto saltMaybe = reader.TryU64();
            const auto tokenMaybe = reader.TryU64();
            if ( saltMaybe and tokenMaybe and fromServer( *saltMaybe ) and not mJoiningMaybe->mTokenMaybe )
            {
                mJoiningMaybe->mTokenMaybe = *tokenMaybe;
                mJoiningMaybe->mAskedAt = -1e9;
            }
            break;
        }
        case Kind::Answer:
        {
            const auto gameMaybe = reader.TryU64();
            const auto saltMaybe = reader.TryU64();
            const auto tokenMaybe = reader.TryU64();
            if ( mAccepting and gameMaybe and *gameMaybe == mGame and saltMaybe and tokenMaybe )
                HeardAnswer( datagram.mFrom, *saltMaybe, *tokenMaybe, now );
            break;
        }
        case Kind::Accepted:
        {
            const auto saltMaybe = reader.TryU64();
            if ( saltMaybe and fromServer( *saltMaybe ) and mJoiningMaybe->mTokenMaybe )
            {
                const u64 token = *mJoiningMaybe->mTokenMaybe;
                mJoiningMaybe.reset();
                Connect( datagram.mFrom, token, now );
            }
            break;
        }
        case Kind::Refused:
        {
            const auto saltMaybe = reader.TryU64();
            const auto reasonMaybe = reader.TryText();
            if ( saltMaybe and reasonMaybe and fromServer( *saltMaybe ) )
            {
                mJoiningMaybe.reset();
                mEvents.push_back( Event{ .mKind = EventKind::Left,
                                          .mPeerHandle = {},
                                          .mReason = string( reasonMaybe->substr( 0, cLongestReason ) ) } );
            }
            break;
        }
        case Kind::Packet:
        {
            const auto tokenMaybe = reader.TryU64();
            const auto peerHandleMaybe = tokenMaybe ? tryPeerOf( *tokenMaybe ) : nullopt;
            if ( peerHandleMaybe )
                mPeers.TryGet( *peerHandleMaybe )->mConnection.Receive( *reader.TryBytes( reader.Left() ), now );
            break;
        }
        case Kind::Bye:
        {
            const auto tokenMaybe = reader.TryU64();
            const auto reasonMaybe = reader.TryText();
            const auto peerHandleMaybe = tokenMaybe and reasonMaybe ? tryPeerOf( *tokenMaybe ) : nullopt;
            if ( peerHandleMaybe )
            {
                mGone.push_back( *tokenMaybe );
                if ( mGone.size() > cGoneKept )
                    mGone.pop_front();
                mPeers.Remove( *peerHandleMaybe );
                mEvents.push_back(
                    Event{ .mKind = EventKind::Left,
                           .mPeerHandle = *peerHandleMaybe,
                           .mReason = string( reasonMaybe->empty() ? "the other side left" : *reasonMaybe ) } );
            }
            break;
        }
        case Kind::Search:
        {
            const auto gameMaybe = reader.TryU64();
            if ( not mAccepting or not gameMaybe or *gameMaybe != mGame )
                break;
            BinaryWriter writer = Begin( Kind::Found );
            writer.U64( mGame );
            writer.U64( Mixed( mSecret[0] ) );
            writer.Text( string_view( mInfo.mName ).substr( 0, cLongestName ) );
            writer.U32( mInfo.mPlayers );
            writer.U32( mInfo.mMostPlayers );
            mDatagrams->Send( datagram.mFrom, writer.Take() );
            break;
        }
        case Kind::Found: break;
    }
}

void NetworkHost::Update( f64 now )
{
    // No more than would keep a frame busy: the rest waits for the next.
    for ( u32 i = 0; i < 4096; ++i )
    {
        const auto datagramMaybe = mDatagrams->TryReceive();
        if ( not datagramMaybe )
            break;
        Heard( *datagramMaybe, now );
    }

    if ( mJoiningMaybe and now - mJoiningMaybe->mSince > cPatience )
    {
        const string address = mJoiningMaybe->mAddress.ToString();
        mJoiningMaybe.reset();
        mEvents.push_back( Event{
            .mKind = EventKind::Left, .mPeerHandle = {}, .mReason = format( "nobody answers at {}", address ) } );
    }
    if ( mJoiningMaybe and now - mJoiningMaybe->mAskedAt >= cAskAgain )
    {
        const bool answering = mJoiningMaybe->mTokenMaybe.has_value();
        BinaryWriter writer = Begin( answering ? Kind::Answer : Kind::Hello );
        writer.U64( mGame );
        writer.U64( mJoiningMaybe->mSalt );
        if ( answering )
            writer.U64( *mJoiningMaybe->mTokenMaybe );
        mDatagrams->Send( mJoiningMaybe->mAddress, writer.Take() );
        mJoiningMaybe->mAskedAt = now;
    }

    for ( const NetworkPeerHandle peerHandle : mPeers.Handles() )
    {
        Peer& peer = *mPeers.TryGet( peerHandle );
        if ( peer.mConnection.Lost( now ) )
        {
            Drop( peerHandle, "the connection was lost" );
            mEvents.push_back(
                Event{ .mKind = EventKind::Left, .mPeerHandle = peerHandle, .mReason = "the connection was lost" } );
            continue;
        }
        peer.mConnection.Update( now, OutTo( peer.mAddress, peer.mToken ) );
    }
}

ServerSearch::ServerSearch( Scope<Datagrams> datagrams, u64 game, u16 port )
    : mDatagrams( std::move( datagrams ) ),
      mGame( game ),
      mPort( port )
{
}

void ServerSearch::Update( f64 now )
{
    if ( now - mAskedAt >= 1.0 )
    {
        BinaryWriter writer = Begin( Kind::Search );
        writer.U64( mGame );
        const string question = writer.Take();
        // This machine by name too: with no network there is no everyone.
        for ( const u32 host : { NetworkAddress::cEveryone, NetworkAddress::cThisMachine } )
            mDatagrams->Send( NetworkAddress{ .mHost = host, .mPort = mPort }, question );
        mAskedAt = now;
    }
    while ( const auto datagramMaybe = mDatagrams->TryReceive() )
    {
        BinaryReader reader( datagramMaybe->mBytes );
        const auto markMaybe = reader.TryU32();
        const auto kindMaybe = reader.TryU8();
        const auto gameMaybe = reader.TryU64();
        const auto runMaybe = reader.TryU64();
        const auto nameMaybe = reader.TryText();
        const auto playersMaybe = reader.TryU32();
        const auto mostMaybe = reader.TryU32();
        if ( not mostMaybe or *markMaybe != cMark or *kindMaybe != static_cast<u8>( Kind::Found ) or
             *gameMaybe != mGame )
            continue;
        const Found heard{ .mAddress = datagramMaybe->mFrom,
                           .mInfo = { .mName = string( nameMaybe->substr( 0, cLongestName ) ),
                                      .mPlayers = *playersMaybe,
                                      .mMostPlayers = *mostMaybe },
                           .mRun = *runMaybe,
                           .mHeardAt = now };
        const auto at = ranges::find( mFound, heard.mRun, &Found::mRun );
        if ( at == mFound.end() )
            mFound.push_back( heard );
        else if ( at->mAddress == heard.mAddress )
            *at = heard;
    }
    erase_if( mFound, [&]( const Found& found ) { return now - found.mHeardAt > 4.0; } );
}
}
