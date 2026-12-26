// A connection over a network that loses, repeats and shuffles: messages
// whole and in order, states the newest alone, silence noticed.
#include "bubble/network/network_connection.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "network/simulated_network.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
struct Pair
{
    explicit Pair( NetworkConditions conditions, u64 seed = 1 ) : mNetwork( conditions, seed ) {}

    SimulatedNetwork mNetwork;
    Scope<Datagrams> mLeftEnd = mNetwork.Open( 1 );
    Scope<Datagrams> mRightEnd = mNetwork.Open( 2 );
    NetworkConnection mLeft{ 0 };
    NetworkConnection mRight{ 0 };

    NetworkConnection::Out FromLeft()
    {
        return [this]( string_view bytes ) { mLeftEnd->Send( { .mHost = 2, .mPort = 1000 }, bytes ); };
    }
    NetworkConnection::Out FromRight()
    {
        return [this]( string_view bytes ) { mRightEnd->Send( { .mHost = 1, .mPort = 1000 }, bytes ); };
    }

    void Turn( f64 dt = 1.0 / 60.0 )
    {
        mNetwork.mNow += dt;
        while ( const auto datagramMaybe = mLeftEnd->TryReceive() )
            mLeft.Receive( datagramMaybe->mBytes, mNetwork.mNow );
        while ( const auto datagramMaybe = mRightEnd->TryReceive() )
            mRight.Receive( datagramMaybe->mBytes, mNetwork.mNow );
        mLeft.Update( mNetwork.mNow, FromLeft() );
        mRight.Update( mNetwork.mNow, FromRight() );
    }
};

string Filled( u32 which, size_t size )
{
    string text = format( "{}:", which );
    while ( text.size() < size )
        text += static_cast<char>( 'a' + ( text.size() * 7 + which ) % 26 );
    return text;
}
}

TEST_CASE( "Messages come whole, once and in order over a network that loses, repeats and shuffles them" )
{
    for ( const u64 seed : { 1, 2, 3 } )
    {
        Pair pair( { .mDelay = 0.04, .mJitter = 0.06, .mLoss = 0.25f, .mTwice = 0.1f }, seed );
        vector<string> sent;
        vector<string> back;
        vector<string> heard;
        vector<string> heardBack;
        for ( u32 i = 0; i < 200; ++i )
        {
            // A few longer than a datagram, one much longer.
            sent.push_back( Filled( i, i == 50 ? 90'000 : i % 20 == 0 ? 3000 : 10 + i ) );
            back.push_back( Filled( i, 5 ) );
        }
        for ( u32 turn = 0; turn < 1200 and ( heard.size() < sent.size() or heardBack.size() < back.size() ); ++turn )
        {
            if ( turn < sent.size() )
            {
                CHECK( pair.mLeft.Send( sent[turn] ) == turn + 1 );
                pair.mRight.Send( back[turn] );
            }
            pair.Turn();
            while ( const auto messageMaybe = pair.mRight.TryTakeMessage() )
                heard.push_back( *messageMaybe );
            while ( const auto messageMaybe = pair.mLeft.TryTakeMessage() )
                heardBack.push_back( *messageMaybe );
        }
        CHECK( heard == sent );
        CHECK( heardBack == back );
        for ( u32 turn = 0; turn < 120; ++turn )
            pair.Turn();
        CHECK( pair.mLeft.HasCome( 200 ) );
        CHECK_FALSE( pair.mLeft.HasCome( 201 ) );
        CHECK_FALSE( pair.mRight.TryTakeMessage() );
    }
}

TEST_CASE( "A message is said to have come only when it and every one before it are there" )
{
    Pair pair( { .mDelay = 0.05 } );
    pair.mLeft.Send( "one" );
    // The first is lost, the second comes.
    pair.mNetwork.mConditions.mLoss = 1;
    pair.Turn();
    pair.mNetwork.mConditions.mLoss = 0;
    pair.mLeft.Send( "two" );
    pair.Turn();
    for ( u32 turn = 0; turn < 8; ++turn )
        pair.Turn();
    CHECK_FALSE( pair.mRight.TryTakeMessage() );
    CHECK_FALSE( pair.mLeft.HasCome( 2 ) );
    for ( u32 turn = 0; turn < 30; ++turn )
        pair.Turn();
    CHECK( pair.mRight.TryTakeMessage() == "one" );
    CHECK( pair.mRight.TryTakeMessage() == "two" );
    CHECK( pair.mLeft.HasCome( 2 ) );
}

TEST_CASE( "States come newer after older or not at all, and those that came are told of" )
{
    Pair pair( { .mDelay = 0.02, .mJitter = 0.08, .mLoss = 0.2f, .mTwice = 0.2f } );
    hmap<u32, string> sent;
    vector<string> heard;
    hset<u32> told;
    for ( u32 turn = 0; turn < 400; ++turn )
    {
        if ( turn < 300 )
        {
            const string state = format( "{:05}", turn );
            sent[pair.mLeft.SendState( state, pair.mNetwork.mNow, pair.FromLeft() )] = state;
        }
        pair.Turn();
        while ( const auto stateMaybe = pair.mRight.TryTakeState() )
            heard.push_back( *stateMaybe );
        for ( const u32 number : pair.mLeft.TakeStatesCome() )
            told.insert( number );
    }
    CHECK( heard.size() > 60 );
    CHECK( ranges::is_sorted( heard ) );
    CHECK( ranges::adjacent_find( heard ) == heard.end() );
    // What is told to have come did; word of a few may be lost.
    hset<string> came( heard.begin(), heard.end() );
    for ( const u32 number : told )
        CHECK( came.contains( sent.at( number ) ) );
    CHECK( told.size() + 5 >= heard.size() );
}

TEST_CASE( "The time there and back is measured, and silence ends a connection" )
{
    Pair pair( { .mDelay = 0.05 } );
    for ( u32 turn = 0; turn < 300; ++turn )
        pair.Turn();
    CHECK( pair.mLeft.RoundTrip() == doctest::Approx( 0.1 ).epsilon( 0.3 ) );
    CHECK_FALSE( pair.mLeft.Lost( pair.mNetwork.mNow ) );
    pair.mNetwork.mConditions.mLoss = 1;
    for ( u32 turn = 0; turn < 60 * 9; ++turn )
        pair.Turn();
    CHECK_FALSE( pair.mLeft.Lost( pair.mNetwork.mNow ) );
    for ( u32 turn = 0; turn < 60 * 2; ++turn )
        pair.Turn();
    CHECK( pair.mLeft.Lost( pair.mNetwork.mNow ) );
}

TEST_CASE( "Bytes that are no packet of a connection change nothing" )
{
    Pair pair( {} );
    Random random( 7 );
    for ( u32 i = 0; i < 3000; ++i )
    {
        string noise( random.Below( 60 ), '\0' );
        for ( char& byte : noise )
            byte = static_cast<char>( random.Below( 256 ) );
        if ( not noise.empty() )
            noise[0] = static_cast<char>( random.Below( 3 ) );
        pair.mRight.Receive( noise, 0 );
    }
    while ( pair.mRight.TryTakeState() )
    {
    }
    CHECK_FALSE( pair.mRight.TryTakeMessage() );
    // Longer than a message may be: refused by the sender itself.
    CHECK_THROWS_AS( pair.mLeft.Send( string( NetworkConnection::cMostMessage + 1, 'a' ) ), logic_error );
}
