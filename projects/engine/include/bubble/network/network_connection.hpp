#pragma once
#include "bubble/network/datagrams.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/function.hpp"

namespace bubble
{
// What two machines agreed to say to each other over datagrams, one end of
// it. Two kinds of things are said:
//   messages  come whole, once and in the order they were sent, whatever is
//             lost on the way - sent again until the other end says they
//             came;
//   states    come once or not at all, never one after a newer - what stands
//             now is worth nothing once there is a newer. Who sent one is
//             told when it came, and sends what is not told of anew.
// Knows neither sockets nor clocks: it is told the time, in seconds, and
// hands over the bytes to send.
class NetworkConnection
{
public:
    // Seconds of silence after which the other end is gone.
    static constexpr f64 cSilence = 10.0;
    // The longest message, and the longest state.
    static constexpr size_t cMostMessage = 256 * 1024;
    static constexpr size_t cMostState = 1100;

    using Out = function<void( string_view bytes )>;

    explicit NetworkConnection( f64 now ) : mHeardAt( now ) {}

    // Its number: 1, 2, 3... A longer one than cMostMessage is a logic_error.
    u64 Send( string_view message );
    // Whether the message of that number, and so every one before it, has
    // come to the other end.
    bool HasCome( u64 message ) const { return message <= mMessagesCome; }

    // Its number, for TakeStatesCome. Goes out at once.
    u32 SendState( string_view state, f64 now, const Out& out );
    // The states the other end has said it got since the last call.
    vector<u32> TakeStatesCome() { return exchange( mStatesCome, {} ); }

    // Sends what is due: messages, again those not said to have come, and
    // word of what came here.
    void Update( f64 now, const Out& out );
    // What came from the other end; bytes that are no such thing are let by.
    void Receive( string_view bytes, f64 now );

    opt<string> TryTakeMessage();
    opt<string> TryTakeState();

    bool Lost( f64 now ) const { return mBroken or now - mHeardAt > cSilence; }
    // Seconds there and back, evened out; 0 until something came back.
    f64 RoundTrip() const { return mRoundTrip; }

private:
    // A piece of a message that fits a datagram.
    struct Piece
    {
        string mBytes;
        bool mLast = false;
        bool mCome = false;
        // Not sent yet: long ago.
        f64 mSentAt = -1e9;
    };
    struct SentPacket
    {
        u32 mNumber = 0;
        f64 mSentAt = 0;
        bool mState = false;
        vector<u64> mPieces;
    };
    struct Incoming
    {
        string mBytes;
        bool mLast = false;
    };

    string Header( u8 kind, f64 now );
    void HeardOf( u32 number, f64 now );
    void Came( u32 newest, u64 before, f64 held, f64 now );
    // How long to wait for word of a packet before it counts as lost.
    f64 Patience() const;

    u32 mNextPacket = 1;
    deque<SentPacket> mSent;
    f64 mSentAt = -1e9;

    // The messages' pieces, from the first not come yet.
    deque<Piece> mPieces;
    u64 mFirstPiece = 0;
    u64 mMessages = 0;
    u64 mMessagesCome = 0;
    vector<u32> mStatesCome;

    // What came: the newest packet, and which of the 64 before it.
    u32 mNewest = 0;
    u64 mBeforeNewest = 0;
    f64 mNewestAt = 0;
    f64 mHeardAt = 0;
    bool mWordDue = false;
    bool mBroken = false;

    map<u64, Incoming> mIncoming;
    u64 mNextIncoming = 0;
    string mAssembling;
    deque<string> mMessagesIn;
    u32 mNewestState = 0;
    deque<string> mStatesIn;

    f64 mRoundTrip = 0;
};
}
