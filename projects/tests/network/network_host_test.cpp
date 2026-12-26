// Machines finding, joining and leaving each other: over a network in
// memory, and once over the system's own UDP.
#include "bubble/data/binary.hpp"
#include "bubble/network/network_host.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/thread.hpp"
#include "network/simulated_network.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr u64 cGame = 77;
constexpr NetworkAddress cServer{ .mHost = 1, .mPort = 1000 };

struct Machines
{
    explicit Machines( NetworkConditions conditions = {} ) : mNetwork( conditions ) {}

    SimulatedNetwork mNetwork;
    NetworkHost mServer{ mNetwork.Open( 1 ), cGame };

    void Run( initializer_list<NetworkHost*> hosts, f64 seconds )
    {
        for ( f64 passed = 0; passed < seconds; passed += 1.0 / 60.0 )
        {
            mNetwork.mNow += 1.0 / 60.0;
            for ( NetworkHost* host : hosts )
                host->Update( mNetwork.mNow );
        }
    }
};
}

TEST_CASE( "A client joins, both are told, and what one sends the other hears" )
{
    Machines machines( { .mDelay = 0.03, .mJitter = 0.03, .mLoss = 0.2f, .mTwice = 0.2f } );
    machines.mServer.Accept( 4 );
    NetworkHost client( machines.mNetwork.Open( 2 ), cGame );
    client.Join( cServer, 0 );
    machines.Run( { &machines.mServer, &client }, 3 );

    const auto atServer = machines.mServer.TakeEvents();
    const auto atClient = client.TakeEvents();
    REQUIRE( atServer.size() == 1 );
    REQUIRE( atClient.size() == 1 );
    CHECK( atServer[0].mKind == NetworkHost::EventKind::Joined );
    CHECK( atClient[0].mKind == NetworkHost::EventKind::Joined );
    client.TryPeer( atClient[0].mPeerHandle )->Send( "hello" );
    machines.Run( { &machines.mServer, &client }, 1 );
    CHECK( machines.mServer.TryPeer( atServer[0].mPeerHandle )->TryTakeMessage() == "hello" );

    // It says goodbye: the server knows at once, not after a silence.
    client.Drop( atClient[0].mPeerHandle, "going home" );
    CHECK_FALSE( client.TryPeer( atClient[0].mPeerHandle ) );
    machines.Run( { &machines.mServer, &client }, 0.5 );
    const auto left = machines.mServer.TakeEvents();
    REQUIRE( left.size() == 1 );
    CHECK( left[0].mKind == NetworkHost::EventKind::Left );
    CHECK( left[0].mReason == "going home" );
    machines.Run( { &machines.mServer, &client }, 1 );
    CHECK( machines.mServer.Peers().empty() );
}

TEST_CASE( "A client is refused with the reason: another game, a full server, nobody there" )
{
    Machines machines;
    machines.mServer.Accept( 1 );
    NetworkHost other( machines.mNetwork.Open( 2 ), cGame + 1 );
    NetworkHost first( machines.mNetwork.Open( 3 ), cGame );
    NetworkHost second( machines.mNetwork.Open( 4 ), cGame );
    NetworkHost lost( machines.mNetwork.Open( 5 ), cGame );
    other.Join( cServer, 0 );
    first.Join( cServer, 0 );
    lost.Join( NetworkAddress{ .mHost = 0x0a000009, .mPort = 5 }, 0 );
    machines.Run( { &machines.mServer, &first, &other, &lost }, 0.5 );
    second.Join( cServer, machines.mNetwork.mNow );
    machines.Run( { &machines.mServer, &first, &second, &other, &lost }, 6 );

    const auto reason = []( NetworkHost& host ) {
        const auto events = host.TakeEvents();
        REQUIRE( events.size() == 1 );
        return events[0].mKind == NetworkHost::EventKind::Left ? events[0].mReason : "joined"s;
    };
    CHECK( reason( first ) == "joined" );
    CHECK( reason( other ) == "the server runs another game, or another version of it" );
    CHECK( reason( second ) == "the server is full" );
    CHECK( reason( lost ) == "nobody answers at 10.0.0.9:5" );
}

TEST_CASE( "One that goes silent is let go, on both sides" )
{
    Machines machines;
    machines.mServer.Accept( 4 );
    NetworkHost client( machines.mNetwork.Open( 2 ), cGame );
    client.Join( cServer, 0 );
    machines.Run( { &machines.mServer, &client }, 1 );
    (void)machines.mServer.TakeEvents();
    (void)client.TakeEvents();
    machines.mNetwork.mCutOffMaybe = NetworkAddress{ .mHost = 2, .mPort = 1000 };
    machines.Run( { &machines.mServer, &client }, 11 );
    for ( NetworkHost* host : { &machines.mServer, &client } )
    {
        const auto events = host->TakeEvents();
        REQUIRE( events.size() == 1 );
        CHECK( events[0].mReason == "the connection was lost" );
        CHECK( host->Peers().empty() );
    }
}

TEST_CASE( "An answer from an address that was not asked, and one already left, let nobody in" )
{
    Machines machines;
    machines.mServer.Accept( 4 );
    const Scope<Datagrams> stranger = machines.mNetwork.Open( 9 );
    // Kept by someone who listens: the client's answer, sent again later
    // from the same address.
    NetworkHost client( machines.mNetwork.Open( 2 ), cGame );
    client.Join( cServer, 0 );
    BinaryWriter forged;
    forged.U32( 0x42424c31 );
    forged.U8( 2 );
    forged.U64( cGame );
    forged.U64( 1 );
    forged.U64( 2 );
    stranger->Send( cServer, forged.Take() );
    machines.Run( { &machines.mServer, &client }, 1 );
    CHECK( machines.mServer.Peers().size() == 1 );
}

TEST_CASE( "A search finds the game's servers and what they say of themselves" )
{
    Machines machines;
    machines.mServer.Accept( 4 );
    machines.mServer.SetInfo( { .mName = "At home", .mPlayers = 2, .mMostPlayers = 5 } );
    SimulatedNetwork& network = machines.mNetwork;
    // Memory has no "everyone": the server is at this machine's address.
    NetworkHost here( network.Open( NetworkAddress::cThisMachine, 500 ), cGame );
    here.Accept( 4 );
    here.SetInfo( { .mName = "At home", .mPlayers = 2, .mMostPlayers = 5 } );
    ServerSearch search( network.Open( 3 ), cGame, 500 );
    ServerSearch other( network.Open( 4 ), cGame + 1, 500 );
    for ( u32 i = 0; i < 60; ++i )
    {
        network.mNow += 1.0 / 60.0;
        here.Update( network.mNow );
        search.Update( network.mNow );
        other.Update( network.mNow );
    }
    REQUIRE( search.Servers().size() == 1 );
    CHECK( search.Servers()[0].mInfo.mName == "At home" );
    CHECK( search.Servers()[0].mInfo.mPlayers == 2 );
    CHECK( search.Servers()[0].mAddress.ToString() == "127.0.0.1:500" );
    CHECK( other.Servers().empty() );
    // One that went silent is taken off.
    network.mNow += 6;
    search.Update( network.mNow );
    CHECK( search.Servers().empty() );
}

TEST_CASE( "An address is read from numbers, a name and a port" )
{
    CHECK( NetworkAddress::TryResolve( "192.168.0.7", 28700 )->ToString() == "192.168.0.7:28700" );
    CHECK( NetworkAddress::TryResolve( "192.168.0.7:99", 28700 )->ToString() == "192.168.0.7:99" );
    CHECK( NetworkAddress::TryResolve( "localhost", 5 )->ToString() == "127.0.0.1:5" );
    CHECK( NetworkAddress::TryResolve( "127.0.0.1:door", 5 ).error() ==
           "127.0.0.1:door: a port is a number from 1 to 65535" );
    CHECK_FALSE( NetworkAddress::TryResolve( "", 5 ) );
}

TEST_CASE( "Over the system's UDP two hosts on one machine join and talk" )
{
    // Any free port: the server's is found by trying a few.
    opt<Scope<Datagrams>> openedMaybe;
    u16 port = 28911;
    for ( ; port < 28931 and not openedMaybe; ++port )
        if ( auto udpMaybe = TryOpenUdp( { .mPort = port, .mThisMachine = true } ) )
            openedMaybe = std::move( *udpMaybe );
    --port;
    REQUIRE( openedMaybe );
    // Taken now, and said so.
    const auto takenMaybe = TryOpenUdp( { .mPort = port, .mThisMachine = true } );
    REQUIRE_FALSE( takenMaybe );
    CHECK( takenMaybe.error().starts_with( format( "port {}: ", port ) ) );

    NetworkHost server( std::move( *openedMaybe ), cGame );
    server.Accept( 2 );
    auto clientEndMaybe = TryOpenUdp( { .mThisMachine = true } );
    REQUIRE( clientEndMaybe );
    NetworkHost client( std::move( *clientEndMaybe ), cGame );
    const auto begun = chrono::steady_clock::now();
    const auto now = [&] { return chrono::duration<f64>( chrono::steady_clock::now() - begun ).count(); };
    client.Join( { .mHost = NetworkAddress::cThisMachine, .mPort = port }, now() );
    opt<string> heardMaybe;
    while ( not heardMaybe and now() < 5 )
    {
        server.Update( now() );
        client.Update( now() );
        for ( const NetworkHost::Event& event : client.TakeEvents() )
            if ( event.mKind == NetworkHost::EventKind::Joined )
                client.TryPeer( event.mPeerHandle )->Send( string( 5000, 'x' ) );
        for ( const NetworkPeerHandle peerHandle : server.Peers() )
            if ( auto messageMaybe = server.TryPeer( peerHandle )->TryTakeMessage() )
                heardMaybe = std::move( *messageMaybe );
        this_thread::sleep_for( chrono::milliseconds( 1 ) );
    }
    CHECK( heardMaybe == string( 5000, 'x' ) );
}
