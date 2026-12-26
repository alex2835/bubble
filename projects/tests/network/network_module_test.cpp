// Worlds that play together: a server and its clients, their entities,
// values and events, over a network that is late and loses some.
#include "bubble/physics/physics.hpp"
#include "bubble/types/algorithm.hpp"
#include "network/network_machines.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
// Spawns a hero for whoever joins and says what it hears.
constexpr string_view cMatch = R"(
props { hero = asset() }
locals { heroes = {} :: { [number]: entity } }

function on_player_joined( self, player )
    record( "joined " .. player )
    local hero = spawn( self.hero, nil, vector.create( player * 10, 0, 0 ) )
    hero.networked.owner = player
    self.heroes[player] = hero
end

function on_player_left( self, player )
    record( "left " .. player .. " " .. tostring( self.heroes[player].alive ) )
end
)";

// Walks by itself where it is its own; its health is the server's.
constexpr string_view cHero = R"(
synced { health = 100 }
owned { gun = "none" }

function on_start( self )
    record( "hero " .. self.entity.networked.owner .. " " .. self.health .. " " .. self.gun )
    if self.entity.networked.mine then
        self.gun = "pistol " .. network.player()
    end
    network.on( "hurt", function( self, from, who, by )
        if who == self.entity and network.is_server() then
            self.health -= by
            network.to_all( "hurt_seen", who, from )
        end
    end )
    network.on( "hurt_seen", function( self, from, who, by )
        if who == self.entity then
            record( "seen " .. self.entity.networked.owner .. " by " .. by .. " from " .. from )
        end
    end )
end

function on_fixed_update( self, dt )
    if self.entity.networked.mine then
        self.entity.transform.position += vector.create( 0, 0, dt )
    end
end

function on_synced( self, name )
    record( name .. " of " .. self.entity.networked.owner .. " " .. tostring( self[name] ) )
end
)";

struct Match
{
    explicit Match( NetworkConditions conditions = { .mDelay = 0.03 } ) : mNetwork( conditions ) {}

    SimulatedNetwork mNetwork;
    SharedProject mProject;
    AssetId mHeroScript = mProject.Script( "scripts/hero.luau", cHero );
    AssetId mHero = mProject.Prefab( "prefabs/hero.prefab", mHeroScript );
    AssetId mMatch = mProject.Script( "scripts/match.luau", cMatch );
    AssetId mLevel = mProject.IdOf( "levels/arena.scene" );
    Machine mServer{ mProject, mNetwork, 1 };

    function<void( Scene& )> Level()
    {
        return [this]( Scene& scene ) {
            const Entity match = AddScripted( scene, "match", mMatch );
            scene.Get<Script>( match ).mProps = Value( Value::Record{ { "hero"_n, Value( mHero ) } } );
        };
    }
    void Host( const ServerOptions& options = { .mName = "test" } )
    {
        mServer.Play( mLevel, Level() );
        const auto hostedMaybe = mServer.mSession->TryHost( options );
        REQUIRE_MESSAGE( hostedMaybe, hostedMaybe.error() );
    }
    // Plays a level of its own - a menu - until the server says which.
    void Join( Machine& client )
    {
        client.Play( mProject.IdOf( "levels/menu.scene" ), Level() );
        client.mSession->Join( "0.0.0.1" );
    }
};

// The heroes in a machine's world by whose they are.
hmap<u32, Entity> HeroesIn( Machine& machine )
{
    hmap<u32, Entity> heroes;
    machine.GetScene().ForEach<Networked>(
        [&]( Entity entity, const Networked& networked ) { heroes[static_cast<u32>( networked.mOwner )] = entity; } );
    return heroes;
}

vec3 PositionIn( Machine& machine, Entity entity )
{
    return machine.GetScene().Get<Transform>( entity ).mPosition;
}
}

TEST_CASE( "Offline a world is a server with one player, its events coming back to it" )
{
    Match match;
    match.mServer.Play( match.mLevel, match.Level() );
    Turns( match.mNetwork, { &match.mServer }, 10 );
    CHECK( match.mServer.TakeRecorded() == vector<string>{ "joined 1", "hero 1 100 none" } );
    const auto heroes = HeroesIn( match.mServer );
    REQUIRE( heroes.contains( 1 ) );
    CHECK( PositionIn( match.mServer, heroes.at( 1 ) ).x == 10.0f );
    CHECK( match.mServer.Self( heroes.at( 1 ) )["gun"].TryAs<string>() == "pistol 1" );
    CHECK( match.mServer.mSession->Players().size() == 1 );
}

TEST_CASE( "What a script says of itself as it starts names it on the other machines too" )
{
    Match match;
    match.mHeroScript = match.mProject.Script( "scripts/hero.luau", R"(
synced { title = "" }
function on_start( self )
    network.on( "born", function( self, from, who )
        if who == self.entity then record( "born " .. self.title ) end
    end )
    if network.is_server() then
        self.title = "hero " .. self.entity.networked.owner
        network.to_all( "born", self.entity )
    end
end
)" );
    match.Host();
    Machine client( match.mProject, match.mNetwork, 2 );
    match.Join( client );
    Turns( match.mNetwork, { &match.mServer, &client }, 120 );
    const vector<string> heard = client.TakeRecorded();
    CHECK( ranges::contains( heard, "born hero 2" ) );
}

TEST_CASE( "A client is taken to the server's level, where everyone has everyone's hero, moved by its owner" )
{
    Match match( { .mDelay = 0.03, .mJitter = 0.03, .mLoss = 0.1f, .mTwice = 0.05f } );
    match.Host();
    Machine first( match.mProject, match.mNetwork, 2 );
    Machine second( match.mProject, match.mNetwork, 3 );
    match.Join( first );
    Turns( match.mNetwork, { &match.mServer, &first }, 120 );
    CHECK( first.mSession->Status() == NetworkStatus::Joined );
    CHECK( first.mLevels == 1 );
    CHECK( first.mWorld->Level() == match.mLevel );
    match.Join( second );
    Turns( match.mNetwork, { &match.mServer, &first, &second }, 240 );

    for ( Machine* machine : { &match.mServer, &first, &second } )
    {
        const auto heroes = HeroesIn( *machine );
        CHECK( heroes.size() == 3 );
        for ( const u32 player : { 1u, 2u, 3u } )
        {
            REQUIRE( heroes.contains( player ) );
            const vec3 here = PositionIn( *machine, heroes.at( player ) );
            Machine& owner = player == 1 ? match.mServer : player == 2 ? first : second;
            const vec3 there = PositionIn( owner, HeroesIn( owner ).at( player ) );
            CHECK( here.x == there.x );
            // As its owner has it a moment ago: a meter a second.
            CHECK( here.z <= there.z );
            CHECK( here.z > there.z - 0.45f );
            // What its owner says it holds.
            CHECK( machine->Self( heroes.at( player ) )["gun"].TryAs<string>() == format( "pistol {}", player ) );
        }
        CHECK( machine->mSession->Players().size() == 3 );
    }
    // The server alone hears who comes in; a client's level begins with the
    // heroes there were as they are.
    const auto atServer = match.mServer.TakeRecorded();
    CHECK( ranges::count( atServer, "joined 2"s ) == 1 );
    CHECK( ranges::count( atServer, "gun of 3 pistol 3"s ) == 1 );
    const auto atSecond = second.TakeRecorded();
    CHECK( ranges::count( atSecond, "hero 1 100 pistol 1"s ) == 1 );
    CHECK( ranges::count( atSecond, "hero 3 100 none"s ) == 1 );
}

TEST_CASE( "Others' heroes move evenly, however the network shakes" )
{
    Match match( { .mDelay = 0.04, .mJitter = 0.03, .mLoss = 0.03f } );
    match.Host();
    Machine client( match.mProject, match.mNetwork, 2 );
    match.Join( client );
    Turns( match.mNetwork, { &match.mServer, &client }, 240 );
    f32 before = PositionIn( client, HeroesIn( client ).at( 1 ) ).z;
    f32 slowest = 1e9f;
    f32 fastest = 0;
    for ( u32 i = 0; i < 300; ++i )
    {
        Turns( match.mNetwork, { &match.mServer, &client }, 1 );
        const f32 now = PositionIn( client, HeroesIn( client ).at( 1 ) ).z;
        slowest = min( slowest, ( now - before ) * 60.0f );
        fastest = max( fastest, ( now - before ) * 60.0f );
        before = now;
    }
    // A meter a second it walks.
    CHECK( slowest > 0.6f );
    CHECK( fastest < 1.5f );
}

TEST_CASE( "An event goes to the server and from it to all, its entities the same ones; a synced value follows" )
{
    Match match;
    match.Host();
    Machine client( match.mProject, match.mNetwork, 2 );
    match.Join( client );
    Turns( match.mNetwork, { &match.mServer, &client }, 120 );
    (void)match.mServer.TakeRecorded();
    (void)client.TakeRecorded();

    // The client hurts the host's hero.
    const Entity victim = HeroesIn( client ).at( 1 );
    const AssetId shooter = match.mProject.Script( "scripts/shooter.luau", R"(
props { victim = entity() }
function on_start( self ) network.to_server( "hurt", self.victim, 30 ) end
)" );
    const Entity gun = AddScripted( client.GetScene(), "gun", shooter );
    client.GetScene().Get<Script>( gun ).mProps =
        Value( Value::Record{ { "victim"_n, Value( PathOf( client.GetScene(), victim ) ) } } );
    Turns( match.mNetwork, { &match.mServer, &client }, 40 );

    for ( Machine* machine : { &match.mServer, &client } )
    {
        auto recorded = machine->TakeRecorded();
        ranges::sort( recorded );
        CHECK( recorded == vector<string>{ "health of 1 70", "seen 1 by 2 from 0" } );
    }
    CHECK( client.Self( victim )["health"].TryAs<f64>() == 70 );
}

TEST_CASE( "A client who leaves takes its hero along, everywhere, once the scripts have heard" )
{
    Match match;
    match.Host();
    Machine first( match.mProject, match.mNetwork, 2 );
    Machine second( match.mProject, match.mNetwork, 3 );
    match.Join( first );
    match.Join( second );
    Turns( match.mNetwork, { &match.mServer, &first, &second }, 120 );
    CHECK( HeroesIn( second ).size() == 3 );
    const u32 gone = first.mSession->LocalPlayer();
    first.mSession->Leave();
    Turns( match.mNetwork, { &match.mServer, &second }, 30 );
    CHECK( HeroesIn( match.mServer ).size() == 2 );
    CHECK( HeroesIn( second ).size() == 2 );
    CHECK_FALSE( HeroesIn( second ).contains( gone ) );
    CHECK( ranges::count( match.mServer.TakeRecorded(), format( "left {} true", gone ) ) == 1 );
    CHECK( first.mSession->Status() == NetworkStatus::Offline );

    // The server closes: whoever is left is told why, its world a client's still.
    match.mServer.mSession->Leave();
    Turns( match.mNetwork, { &match.mServer, &second }, 30 );
    CHECK( second.mSession->Status() == NetworkStatus::Offline );
    CHECK( second.mSession->Error() == "the server closed" );
    CHECK( HeroesIn( match.mServer ).size() == 1 );
}

TEST_CASE( "The server's next level is everyone's" )
{
    Match match;
    match.Host();
    Machine client( match.mProject, match.mNetwork, 2 );
    match.Join( client );
    Turns( match.mNetwork, { &match.mServer, &client }, 120 );
    (void)match.mServer.TakeRecorded();
    const AssetId next = match.mProject.IdOf( "levels/next.scene" );
    match.mServer.mWorld->Get<Game>().LoadLevel( next );
    Turns( match.mNetwork, { &match.mServer, &client }, 90 );
    CHECK( client.mWorld->Level() == next );
    CHECK( HeroesIn( client ).size() == 2 );
    // Everyone joins it anew.
    CHECK( ranges::count( match.mServer.TakeRecorded(), "joined 2"s ) == 1 );
    // The same level again is another one too.
    match.mServer.mWorld->Get<Game>().LoadLevel( next );
    Turns( match.mNetwork, { &match.mServer, &client }, 90 );
    CHECK( client.mLevels == 3 );
    CHECK( HeroesIn( client ).size() == 2 );
}

TEST_CASE( "The level's own networked entities are one on every machine: moved, valued and gone by the server" )
{
    SimulatedNetwork network( { .mDelay = 0.02 } );
    SharedProject project;
    const AssetId lift = project.Script( "scripts/lift.luau", R"(
synced { floor = 1, riders = {} :: { entity } }
function on_fixed_update( self, dt )
    if self.entity.networked.mine and self.floor == 2 then
        self.entity.transform.position = vector.create( 0, 3, 0 )
    end
end
function on_synced( self, name ) record( name ) end
)" );
    const AssetId level = project.IdOf( "levels/a.scene" );
    const auto build = [&]( Scene& scene ) {
        AddScripted( scene, "lift", lift, true );
        AddScripted( scene, "door", lift, true );
        AddScripted( scene, "gone", lift, true );
    };
    Machine server( project, network, 1 );
    Machine client( project, network, 2 );
    server.Play( level, build );
    REQUIRE( server.mSession->TryHost( { .mName = "a", .mDedicated = true } ) );
    Turns( network, { &server }, 10 );
    server.GetScene().Destroy( *server.TryFind( "/gone" ) );
    server.Self( *server.TryFind( "/door" ) )["floor"] = 2;
    server.Self( *server.TryFind( "/lift" ) )["riders"] = [&] {
        LuaTable riders = server.mWorld->Get<ScriptRuntime>().Lua().NewTable();
        riders.Append( *server.TryFind( "/door" ) );
        return riders;
    }();
    Turns( network, { &server }, 10 );

    client.Play( project.IdOf( "levels/menu.scene" ), build );
    client.mSession->Join( "0.0.0.1:28700" );
    Turns( network, { &server, &client }, 90 );
    CHECK_FALSE( client.TryFind( "/gone" ) );
    const Entity door = *client.TryFind( "/door" );
    CHECK( client.Self( door )["floor"].TryAs<f64>() == 2 );
    CHECK( PositionIn( client, door ).y == 3.0f );
    // An entity in a value is this machine's own.
    CHECK( client.Self( *client.TryFind( "/lift" ) )["riders"][1].TryAs<Entity>() == door );
    // The dedicated server is no player.
    CHECK( server.mSession->Players().size() == 1 );
    // Given to the client, it is the client's to move.
    server.GetScene().Get<Networked>( *server.TryFind( "/lift" ) ).mOwner = 2;
    server.GetScene().NotifyFieldChanged( *server.TryFind( "/lift" ), "networked"_n, "owner"_n );
    Turns( network, { &server, &client }, 20 );
    client.GetScene().Get<Transform>( *client.TryFind( "/lift" ) ).mPosition = vec3( 1, 2, 3 );
    Turns( network, { &server, &client }, 30 );
    CHECK( glm::distance( PositionIn( server, *server.TryFind( "/lift" ) ), vec3( 1, 2, 3 ) ) < 1e-4f );
}

TEST_CASE( "What a client may not do it is told: spawn for all, destroy, own, speak to all" )
{
    Match match;
    match.Host();
    Machine client( match.mProject, match.mNetwork, 2 );
    match.Join( client );
    Turns( match.mNetwork, { &match.mServer, &client }, 120 );
    const AssetId cheat = match.mProject.Script( "scripts/cheat.luau", R"(
props { hero = asset() }
function on_start( self )
    spawn( self.hero )
    network.to_all( "hurt_seen" )
end
)" );
    const LogWatch log;
    const Entity entity = AddScripted( client.GetScene(), "cheat", cheat );
    client.GetScene().Get<Script>( entity ).mProps = Value( Value::Record{ { "hero"_n, Value( match.mHero ) } } );
    const Entity host = HeroesIn( client ).at( 1 );
    client.GetScene().Get<Networked>( host ).mOwner = 2;
    client.GetScene().NotifyFieldChanged( host, "networked"_n, "owner"_n );
    Turns( match.mNetwork, { &match.mServer, &client }, 20 );
    CHECK( log.Saw( LogLevel::Error, { "made on a client, so it is on this machine alone" } ) );
    CHECK( log.Saw( LogLevel::Error, { "network.to_all( \"hurt_seen\" ) is the server's" } ) );
    CHECK( log.Saw( LogLevel::Error, { "networked.owner is the server's to set" } ) );
    CHECK( HeroesIn( match.mServer ).size() == 2 );
    client.GetScene().Destroy( host );
    Turns( match.mNetwork, { &match.mServer, &client }, 5 );
    CHECK( log.Saw( LogLevel::Error, { "the server destroys it" } ) );
}

TEST_CASE( "A body another machine moves is kinematic here, and falls again when it is ours" )
{
    SimulatedNetwork network( { .mDelay = 0.02 } );
    SharedProject project;
    const AssetId crate = project.Prefab( "prefabs/crate.prefab", nullopt,
                                          R"(, "rigid_body": {}, "box_collider": { "size": [1, 1, 1] })" );
    const AssetId script = project.Script( "scripts/crates.luau", R"(
props { crate = asset() }
function on_start( self )
    if network.is_server() then spawn( self.crate, nil, vector.create( 0, 100, 0 ) ) end
end
)" );
    const auto build = [&]( Scene& scene ) {
        scene.Get<Script>( AddScripted( scene, "crates", script ) ).mProps =
            Value( Value::Record{ { "crate"_n, Value( crate ) } } );
    };
    Machine server( project, network, 1 );
    Machine client( project, network, 2 );
    server.mApp.AddModule( PhysicsModule( server.mAssets ) );
    client.mApp.AddModule( PhysicsModule( client.mAssets ) );
    const AssetId level = project.IdOf( "levels/a.scene" );
    server.Play( level, build );
    REQUIRE( server.mSession->TryHost( { .mName = "a" } ) );
    client.Play( project.IdOf( "levels/menu.scene" ), build );
    client.mSession->Join( "0.0.0.1" );
    Turns( network, { &server, &client }, 90 );
    const Entity here = *client.TryFind( "/crate" );
    const Entity there = *server.TryFind( "/crate" );
    CHECK( client.GetScene().Get<RigidBody>( here ).mKinematic );
    CHECK_FALSE( server.GetScene().Get<RigidBody>( there ).mKinematic );
    const f32 falling = PositionIn( client, here ).y - PositionIn( server, there ).y;
    CHECK( falling > 0.2f );
    CHECK( falling < 5.0f );
    server.GetScene().Get<Networked>( there ).mOwner = 2;
    server.GetScene().NotifyFieldChanged( there, "networked"_n, "owner"_n );
    Turns( network, { &server, &client }, 30 );
    CHECK_FALSE( client.GetScene().Get<RigidBody>( here ).mKinematic );
    CHECK( server.GetScene().Get<RigidBody>( there ).mKinematic );
    CHECK( PositionIn( server, there ).y > PositionIn( client, here ).y );
}

TEST_CASE( "A world put back to a snapshot goes on with its networked entities" )
{
    Match match;
    match.mServer.Play( match.mLevel, match.Level() );
    Turns( match.mNetwork, { &match.mServer }, 10 );
    const WorldSnapshot snapshot = match.mServer.mWorld->Snapshot();
    const Entity hero = HeroesIn( match.mServer ).at( 1 );
    const f32 was = PositionIn( match.mServer, hero ).z;
    Turns( match.mNetwork, { &match.mServer }, 60 );
    match.mServer.mWorld->Restore( snapshot );
    Turns( match.mNetwork, { &match.mServer }, 30 );
    // It walks on: it is this machine's still.
    CHECK( PositionIn( match.mServer, hero ).z == doctest::Approx( was + 0.5f ).epsilon( 0.05 ) );
}

TEST_CASE( "Nothing is said of what stands, and noise from a client harms no one" )
{
    Match match( { .mDelay = 0.01 } );
    match.Host();
    Machine client( match.mProject, match.mNetwork, 2 );
    match.Join( client );
    Turns( match.mNetwork, { &match.mServer, &client }, 120 );
    // The heroes stop.
    for ( Machine* machine : { &match.mServer, &client } )
        for ( const auto& [player, hero] : HeroesIn( *machine ) )
            machine->mWorld->Get<ScriptRuntime>().Destroy(
                machine->GetScene().Get<ScriptInstance>( hero ).mInstanceHandle );
    Turns( match.mNetwork, { &match.mServer, &client }, 60 );
    const u64 before = match.mNetwork.mBytesSent;
    Turns( match.mNetwork, { &match.mServer, &client }, 60 );
    CHECK( match.mNetwork.mBytesSent - before < 1500 );

    Random random( 5 );
    for ( u32 i = 0; i < 2000; ++i )
    {
        string noise( 1 + random.Below( 40 ), '\0' );
        for ( char& byte : noise )
            byte = static_cast<char>( random.Below( i % 2 == 0 ? 6 : 256 ) );
        client.mSession->Send( NetworkSession::cServer, noise );
        (void)client.mSession->TrySendState( NetworkSession::cServer, noise );
    }
    Turns( match.mNetwork, { &match.mServer, &client }, 120 );
    CHECK( client.mSession->Status() == NetworkStatus::Joined );
    CHECK( HeroesIn( match.mServer ).size() == 2 );
    CHECK( isfinite( PositionIn( match.mServer, HeroesIn( match.mServer ).at( 2 ) ).x ) );
}
