#include "bubble/network/network_connection.hpp"
#include "bubble/data/binary.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"

namespace bubble
{
namespace
{
enum class PacketKind : u8
{
    // Pieces of messages, or none: word of what came.
    Pieces = 0,
    State = 1,
};

// What a packet has before its body: the kind, its number, the newest come,
// the 64 before that, how long ago the newest came.
constexpr size_t cHeader = 1 + 4 + 4 + 8 + 2;
// A piece's own: its number, whether it ends a message, its length.
constexpr size_t cPieceHeader = 8 + 1 + 2;
constexpr size_t cMostPiece = 1024;
// Room left for whoever puts the packet in a datagram.
constexpr size_t cMostPacket = cMostDatagram - 40;
static_assert( cHeader + cPieceHeader + cMostPiece <= cMostPacket );
static_assert( cHeader + NetworkConnection::cMostState <= cMostPacket );

// How many pieces are on their way at once, and how many datagrams of them
// go at one time: a big message is spread rather than thrown.
constexpr size_t cPiecesOut = 256;
constexpr u32 cPacketsAtOnce = 24;
// Said at least this often, so that the other end knows we are here.
constexpr f64 cWord = 0.25;
// A packet not told of by then never will be.
constexpr f64 cForgotten = 3.0;
}

u64 NetworkConnection::Send( string_view message )
{
    if ( message.size() > cMostMessage )
        throw logic_error( format( "NetworkConnection::Send of {} bytes: {} at most", message.size(), cMostMessage ) );
    size_t at = 0;
    do
    {
        const string_view piece = message.substr( at, cMostPiece );
        at += piece.size();
        mPieces.push_back( Piece{ .mBytes = string( piece ), .mLast = at == message.size() } );
    } while ( at < message.size() );
    return ++mMessages;
}

string NetworkConnection::Header( u8 kind, f64 now )
{
    BinaryWriter writer;
    writer.U8( kind );
    writer.U32( mNextPacket );
    writer.U32( mNewest );
    writer.U64( mBeforeNewest );
    writer.U16( static_cast<u16>( clamp( ( now - mNewestAt ) * 1000.0, 0.0, 65535.0 ) ) );
    mWordDue = false;
    mSentAt = now;
    return writer.Take();
}

u32 NetworkConnection::SendState( string_view state, f64 now, const Out& out )
{
    if ( state.size() > cMostState )
        throw logic_error( format( "NetworkConnection::SendState of {} bytes: {} at most", state.size(), cMostState ) );
    const string packet = Header( static_cast<u8>( PacketKind::State ), now ) + string( state );
    mSent.push_back( SentPacket{ .mNumber = mNextPacket, .mSentAt = now, .mState = true, .mPieces = {} } );
    out( packet );
    return mNextPacket++;
}

f64 NetworkConnection::Patience() const
{
    return mRoundTrip == 0 ? 0.25 : max( 0.05, mRoundTrip * 1.5 + 0.03 );
}

void NetworkConnection::Update( f64 now, const Out& out )
{
    while ( not mSent.empty() and now - mSent.front().mSentAt > cForgotten )
        mSent.pop_front();

    const f64 patience = Patience();
    size_t at = 0;
    const size_t end = min( mPieces.size(), cPiecesOut );
    for ( u32 packets = 0; packets < cPacketsAtOnce; ++packets )
    {
        string body;
        vector<u64> pieces;
        for ( ; at < end; ++at )
        {
            Piece& piece = mPieces[at];
            if ( piece.mCome or now - piece.mSentAt < patience )
                continue;
            if ( cHeader + body.size() + cPieceHeader + piece.mBytes.size() > cMostPacket )
                break;
            BinaryWriter writer;
            writer.U64( mFirstPiece + at );
            writer.U8( piece.mLast ? 1 : 0 );
            writer.U16( static_cast<u16>( piece.mBytes.size() ) );
            writer.Bytes( piece.mBytes );
            body += writer.Take();
            piece.mSentAt = now;
            pieces.push_back( mFirstPiece + at );
        }
        if ( pieces.empty() )
            break;
        out( Header( static_cast<u8>( PacketKind::Pieces ), now ) + body );
        mSent.push_back(
            SentPacket{ .mNumber = mNextPacket++, .mSentAt = now, .mState = false, .mPieces = std::move( pieces ) } );
    }
    if ( mWordDue or now - mSentAt >= cWord )
    {
        out( Header( static_cast<u8>( PacketKind::Pieces ), now ) );
        mSent.push_back( SentPacket{ .mNumber = mNextPacket++, .mSentAt = now, .mState = false, .mPieces = {} } );
    }
}

void NetworkConnection::HeardOf( u32 number, f64 now )
{
    if ( number > mNewest )
    {
        const u32 ahead = number - mNewest;
        mBeforeNewest = ahead < 64 ? mBeforeNewest << ahead : 0;
        if ( mNewest != 0 and ahead <= 64 )
            mBeforeNewest |= u64{ 1 } << ( ahead - 1 );
        mNewest = number;
        mNewestAt = now;
    }
    else if ( const u32 behind = mNewest - number; behind >= 1 and behind <= 64 )
        mBeforeNewest |= u64{ 1 } << ( behind - 1 );
}

void NetworkConnection::Came( u32 newest, u64 before, f64 held, f64 now )
{
    const auto told = [&]( u32 number ) {
        if ( number > newest )
            return false;
        const u32 behind = newest - number;
        return behind == 0 or ( behind <= 64 and ( before >> ( behind - 1 ) & 1 ) != 0 );
    };
    erase_if( mSent, [&]( const SentPacket& packet ) {
        if ( not told( packet.mNumber ) )
            return false;
        if ( packet.mNumber == newest )
        {
            const f64 sample = max( 1e-4, now - packet.mSentAt - held );
            mRoundTrip = mRoundTrip == 0 ? sample : mRoundTrip + ( sample - mRoundTrip ) * 0.1;
        }
        if ( packet.mState )
            mStatesCome.push_back( packet.mNumber );
        for ( const u64 piece : packet.mPieces )
            if ( piece >= mFirstPiece )
                mPieces[piece - mFirstPiece].mCome = true;
        return true;
    } );
    while ( not mPieces.empty() and mPieces.front().mCome )
    {
        mMessagesCome += mPieces.front().mLast ? 1 : 0;
        mPieces.pop_front();
        ++mFirstPiece;
    }
}

void NetworkConnection::Receive( string_view bytes, f64 now )
{
    BinaryReader reader( bytes );
    const auto kindMaybe = reader.TryU8();
    const auto numberMaybe = reader.TryU32();
    const auto newestMaybe = reader.TryU32();
    const auto beforeMaybe = reader.TryU64();
    const auto heldMaybe = reader.TryU16();
    if ( not kindMaybe or not numberMaybe or not newestMaybe or not beforeMaybe or not heldMaybe or *numberMaybe == 0 or
         *newestMaybe >= mNextPacket )
        return;
    mHeardAt = now;
    Came( *newestMaybe, *beforeMaybe, *heldMaybe / 1000.0, now );

    if ( *kindMaybe == static_cast<u8>( PacketKind::State ) )
    {
        // One after a newer is as lost: what it says may be old, and its
        // sender says it again.
        if ( *numberMaybe <= mNewestState )
            return;
        mNewestState = *numberMaybe;
        mStatesIn.emplace_back( *reader.TryBytes( reader.Left() ) );
        HeardOf( *numberMaybe, now );
        mWordDue = true;
        return;
    }
    while ( reader.Left() > 0 )
    {
        const auto pieceMaybe = reader.TryU64();
        const auto lastMaybe = reader.TryU8();
        const auto lengthMaybe = reader.TryU16();
        const auto bodyMaybe = lengthMaybe ? reader.TryBytes( *lengthMaybe ) : nullopt;
        // Farther ahead than anyone sends: not one of ours, so not told of.
        if ( not pieceMaybe or not lastMaybe or not bodyMaybe or *pieceMaybe >= mNextIncoming + cPiecesOut * 2 )
            return;
        mWordDue = true;
        if ( *pieceMaybe >= mNextIncoming )
            mIncoming.try_emplace( *pieceMaybe, Incoming{ .mBytes = string( *bodyMaybe ), .mLast = *lastMaybe != 0 } );
    }
    HeardOf( *numberMaybe, now );
    while ( not mIncoming.empty() and mIncoming.begin()->first == mNextIncoming )
    {
        const Incoming& piece = mIncoming.begin()->second;
        mAssembling += piece.mBytes;
        // Longer than any message is: whoever sends it is not of ours.
        mBroken = mBroken or mAssembling.size() > cMostMessage;
        if ( piece.mLast )
            mMessagesIn.push_back( exchange( mAssembling, {} ) );
        mIncoming.erase( mIncoming.begin() );
        ++mNextIncoming;
    }
}

opt<string> NetworkConnection::TryTakeMessage()
{
    if ( mMessagesIn.empty() )
        return nullopt;
    string message = std::move( mMessagesIn.front() );
    mMessagesIn.pop_front();
    return message;
}

opt<string> NetworkConnection::TryTakeState()
{
    if ( mStatesIn.empty() )
        return nullopt;
    string state = std::move( mStatesIn.front() );
    mStatesIn.pop_front();
    return state;
}
}
