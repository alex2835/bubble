#include "bubble/network/datagrams.hpp"
#include "bubble/types/format.hpp"

#if defined( _WIN32 )
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#elif not defined( __EMSCRIPTEN__ )
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

// UDP as the system has it: the C library's sockets, seen nowhere else.
namespace bubble
{
string NetworkAddress::ToString() const
{
    return format( "{}.{}.{}.{}:{}", mHost >> 24, ( mHost >> 16 ) & 0xff, ( mHost >> 8 ) & 0xff, mHost & 0xff, mPort );
}

#ifdef __EMSCRIPTEN__
expected<NetworkAddress, string> NetworkAddress::TryResolve( string_view, u16 )
{
    return unexpected( "a page in a browser has no UDP: the game is played over a network on a desktop"s );
}

expected<Scope<Datagrams>, string> TryOpenUdp( const UdpOptions& )
{
    return unexpected( "a page in a browser has no UDP: the game is played over a network on a desktop"s );
}
#else
namespace
{
#ifdef _WIN32
using Socket = SOCKET;
constexpr Socket cNoSocket = INVALID_SOCKET;

void Close( Socket socket )
{
    ::closesocket( socket );
}

string LastError()
{
    return format( "error {}", ::WSAGetLastError() );
}

// Windows' sockets are started once by whoever uses them and stopped as
// many times.
class Winsock
{
public:
    Winsock()
    {
        WSADATA data;
        mStarted = ::WSAStartup( MAKEWORD( 2, 2 ), &data ) == 0;
    }
    ~Winsock()
    {
        if ( mStarted )
            ::WSACleanup();
    }
    Winsock( const Winsock& ) = delete;
    Winsock& operator=( const Winsock& ) = delete;

private:
    bool mStarted = false;
};
#else
using Socket = int;
constexpr Socket cNoSocket = -1;

void Close( Socket socket )
{
    ::close( socket );
}

string LastError()
{
    return std::strerror( errno );
}

struct Winsock
{
    Winsock() {}
};
#endif

sockaddr_in SystemAddress( const NetworkAddress& address )
{
    sockaddr_in system{};
    system.sin_family = AF_INET;
    system.sin_port = htons( address.mPort );
    system.sin_addr.s_addr = htonl( address.mHost );
    return system;
}

class Udp final : public Datagrams
{
public:
    Udp( Socket socket ) : mSocket( socket ) {}
    ~Udp() override { Close( mSocket ); }
    Udp( const Udp& ) = delete;
    Udp& operator=( const Udp& ) = delete;

    void Send( const NetworkAddress& to, string_view bytes ) override
    {
        const sockaddr_in address = SystemAddress( to );
        // One that did not go is one lost on the way: whoever needs it to
        // come sends it again.
        (void)::sendto( mSocket, bytes.data(), static_cast<int>( bytes.size() ), 0,
                        reinterpret_cast<const sockaddr*>( &address ), sizeof( address ) );
    }

    opt<Datagram> TryReceive() override
    {
        // More than any of ours, so that a longer one is seen to be.
        char buffer[2048];
        sockaddr_in from{};
#ifdef _WIN32
        int size = sizeof( from );
#else
        socklen_t size = sizeof( from );
#endif
        const auto received =
            ::recvfrom( mSocket, buffer, sizeof( buffer ), 0, reinterpret_cast<sockaddr*>( &from ), &size );
        if ( received < 0 )
            return nullopt;
        return Datagram{ .mFrom = { .mHost = ntohl( from.sin_addr.s_addr ), .mPort = ntohs( from.sin_port ) },
                         .mBytes = string( buffer, static_cast<size_t>( received ) ) };
    }

private:
    [[maybe_unused]] Winsock mWinsock;
    Socket mSocket;
};
}

expected<NetworkAddress, string> NetworkAddress::TryResolve( string_view text, u16 port )
{
    const Winsock winsock;
    string host( text );
    if ( const size_t colon = host.find( ':' ); colon != string::npos )
    {
        const auto portMaybe = TryParse<u16>( string_view( host ).substr( colon + 1 ) );
        if ( not portMaybe or *portMaybe == 0 )
            return unexpected( format( "{}: a port is a number from 1 to 65535", text ) );
        port = *portMaybe;
        host.resize( colon );
    }
    if ( host.empty() )
        return unexpected( "no address: 192.168.0.7, or the machine's name"s );
    addrinfo wanted{};
    wanted.ai_family = AF_INET;
    wanted.ai_socktype = SOCK_DGRAM;
    addrinfo* found = nullptr;
    if ( ::getaddrinfo( host.c_str(), nullptr, &wanted, &found ) != 0 or found == nullptr )
        return unexpected( format( "{}: no machine of that name or address", host ) );
    const u32 address = ntohl( reinterpret_cast<const sockaddr_in*>( found->ai_addr )->sin_addr.s_addr );
    ::freeaddrinfo( found );
    return NetworkAddress{ .mHost = address, .mPort = port };
}

expected<Scope<Datagrams>, string> TryOpenUdp( const UdpOptions& options )
{
    const Winsock winsock;
    const Socket socket = ::socket( AF_INET, SOCK_DGRAM, IPPROTO_UDP );
    if ( socket == cNoSocket )
        return unexpected( format( "UDP: {}", LastError() ) );
    const auto fail = [&]( const string& what ) {
        string message = format( "{}: {}", what, LastError() );
        Close( socket );
        return unexpected( std::move( message ) );
    };
#ifdef _WIN32
    u_long nonBlocking = 1;
    if ( ::ioctlsocket( socket, FIONBIO, &nonBlocking ) != 0 )
        return fail( "UDP" );
    // Or a datagram to a program that is gone would fail the next receive.
    constexpr DWORD cReportReset = _WSAIOW( IOC_VENDOR, 12 );
    BOOL report = FALSE;
    DWORD returned = 0;
    (void)::WSAIoctl( socket, cReportReset, &report, sizeof( report ), nullptr, 0, &returned, nullptr, nullptr );
#else
    if ( ::fcntl( socket, F_SETFL, ::fcntl( socket, F_GETFL, 0 ) | O_NONBLOCK ) != 0 )
        return fail( "UDP" );
#endif
    // A burst of a level's worth waits here rather than being dropped.
    const int room = 1 << 20;
    (void)::setsockopt( socket, SOL_SOCKET, SO_RCVBUF, reinterpret_cast<const char*>( &room ), sizeof( room ) );
    if ( options.mBroadcast )
    {
        const int on = 1;
        if ( ::setsockopt( socket, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>( &on ), sizeof( on ) ) != 0 )
            return fail( "UDP" );
    }
    // One that only speaks first is given its port as it does.
    if ( options.mPort != 0 or options.mThisMachine )
    {
        const sockaddr_in address = SystemAddress( NetworkAddress{
            .mHost = options.mThisMachine ? NetworkAddress::cThisMachine : 0, .mPort = options.mPort } );
        if ( ::bind( socket, reinterpret_cast<const sockaddr*>( &address ), sizeof( address ) ) != 0 )
            return fail( format( "port {}", options.mPort ) );
    }
    return CreateScope<Udp>( socket );
}
#endif
}
