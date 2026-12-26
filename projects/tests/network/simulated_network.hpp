#pragma once
// A network in memory: datagrams between addresses, late, lost, twice and
// out of order as asked, the same every run.
#include "bubble/core/random.hpp"
#include "bubble/network/datagrams.hpp"
#include "bubble/types/containers.hpp"

namespace bubble::test
{
struct NetworkConditions
{
    // Seconds one way, and up to how much more.
    f64 mDelay = 0;
    f64 mJitter = 0;
    // Shares of datagrams.
    f32 mLoss = 0;
    f32 mTwice = 0;
};

class SimulatedNetwork
{
public:
    explicit SimulatedNetwork( NetworkConditions conditions = {}, u64 seed = 1 )
        : mConditions( conditions ),
          mRandom( seed )
    {
    }

    f64 mNow = 0;
    NetworkConditions mConditions;
    // Nothing gets through to or from it.
    opt<NetworkAddress> mCutOffMaybe;
    u64 mBytesSent = 0;

    Scope<Datagrams> Open( u32 host, u16 port = 1000 )
    {
        return CreateScope<End>( *this, NetworkAddress{ .mHost = host, .mPort = port } );
    }

private:
    struct OnItsWay
    {
        f64 mAt = 0;
        NetworkAddress mTo;
        Datagram mDatagram;
    };

    class End final : public Datagrams
    {
    public:
        End( SimulatedNetwork& network, NetworkAddress address ) : mNetwork( network ), mAddress( address ) {}

        void Send( const NetworkAddress& to, string_view bytes ) override
        {
            SimulatedNetwork& network = mNetwork;
            network.mBytesSent += bytes.size();
            const u32 copies = network.mRandom.Float() < network.mConditions.mTwice ? 2 : 1;
            for ( u32 i = 0; i < copies; ++i )
                if ( network.mRandom.Float() >= network.mConditions.mLoss and network.mCutOffMaybe != to and
                     network.mCutOffMaybe != mAddress )
                    network.mOnItsWay.push_back(
                        OnItsWay{ .mAt = network.mNow + network.mConditions.mDelay +
                                         network.mConditions.mJitter * f64{ network.mRandom.Float() },
                                  .mTo = to,
                                  .mDatagram = Datagram{ .mFrom = mAddress, .mBytes = string( bytes ) } } );
        }

        opt<Datagram> TryReceive() override
        {
            vector<OnItsWay>& all = mNetwork.mOnItsWay;
            opt<size_t> firstMaybe;
            for ( size_t at = 0; at < all.size(); ++at )
                if ( all[at].mTo == mAddress and all[at].mAt <= mNetwork.mNow and
                     ( not firstMaybe or all[at].mAt < all[*firstMaybe].mAt ) )
                    firstMaybe = at;
            if ( not firstMaybe )
                return nullopt;
            Datagram datagram = std::move( all[*firstMaybe].mDatagram );
            all.erase( all.begin() + static_cast<ptrdiff_t>( *firstMaybe ) );
            return datagram;
        }

    private:
        SimulatedNetwork& mNetwork;
        NetworkAddress mAddress;
    };

    Random mRandom;
    vector<OnItsWay> mOnItsWay;
};
}
