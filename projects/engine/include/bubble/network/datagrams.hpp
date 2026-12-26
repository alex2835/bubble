#pragma once
#include "bubble/types/number.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
// Where a program listens on the network: a machine's IPv4 address and a
// port on it.
struct NetworkAddress
{
    // As its four numbers read: 127.0.0.1 is 0x7f000001.
    u32 mHost = 0;
    u16 mPort = 0;

    static constexpr u32 cThisMachine = 0x7f000001;
    // Every machine of the local network.
    static constexpr u32 cEveryone = 0xffffffff;

    // "192.168.0.7:28700", a name - "localhost", "play.example.com" - or
    // either with no port, which `port` stands for. A name is asked of the
    // system, which may take it seconds.
    static expected<NetworkAddress, string> TryResolve( string_view text, u16 port );
    string ToString() const;

    friend bool operator==( const NetworkAddress&, const NetworkAddress& ) = default;
};

struct Datagram
{
    NetworkAddress mFrom;
    string mBytes;
};

// The largest a datagram of ours is: what goes over the internet in one
// piece, whatever is on the way.
inline constexpr size_t cMostDatagram = 1200;

// What carries bytes between machines in pieces, each on its own: it may be
// lost, come twice or after one sent later. UDP; in tests, memory.
class Datagrams
{
public:
    virtual ~Datagrams() = default;
    virtual void Send( const NetworkAddress& to, string_view bytes ) = 0;
    // The next that has come, without waiting.
    virtual opt<Datagram> TryReceive() = 0;
};

struct UdpOptions
{
    // 0: any the system has free.
    u16 mPort = 0;
    // Heard by programs on this machine alone, which no firewall asks about.
    bool mThisMachine = false;
    // May speak to cEveryone.
    bool mBroadcast = false;
};

// Error: the port is taken, or there is no UDP - in a browser.
expected<Scope<Datagrams>, string> TryOpenUdp( const UdpOptions& options );
}
