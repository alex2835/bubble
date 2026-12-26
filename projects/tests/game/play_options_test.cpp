// A game's command line: how long it plays, from which level, with whom.
#include "bubble/game/play_options.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
expected<PlayOptions, string> TryRead( vector<const char*> arguments )
{
    PlayOptions options;
    for ( int at = 0; at < static_cast<int>( arguments.size() ); ++at )
    {
        const auto takenMaybe =
            TryTakePlayOption( options, static_cast<int>( arguments.size() ), arguments.data(), at );
        if ( not takenMaybe )
            return unexpected( takenMaybe.error() );
        if ( not *takenMaybe )
            return unexpected( string( arguments[static_cast<size_t>( at )] ) + "?" );
    }
    return options;
}
}

TEST_CASE( "A game is hosted, served or joined from the command line" )
{
    const auto serverMaybe = TryRead(
        { "--server", "--port", "1234", "--players", "12", "--name", "At home", "--level", "levels/a.scene" } );
    REQUIRE( serverMaybe );
    CHECK( serverMaybe->mPlay == PlayOptions::Play::Serve );
    CHECK( serverMaybe->mServer.mPort == 1234 );
    CHECK( serverMaybe->mServer.mMostPlayers == 12 );
    CHECK( serverMaybe->mServer.mName == "At home" );
    CHECK( serverMaybe->mLevel == "levels/a.scene" );
    CHECK_FALSE( serverMaybe->TrySeconds() );
    const auto joinMaybe = TryRead( { "--join", "192.168.0.7", "--frames", "120", "--timings" } );
    REQUIRE( joinMaybe );
    CHECK( joinMaybe->mPlay == PlayOptions::Play::Join );
    CHECK( joinMaybe->mAddress == "192.168.0.7" );
    CHECK( joinMaybe->TrySeconds() == 2.0 );
    CHECK( joinMaybe->mTimings );
    CHECK( TryRead( { "--host" } )->mPlay == PlayOptions::Play::Host );

    CHECK( TryRead( { "--port", "70000" } ).error() == "--port 70000: a whole number from 1 to 65535" );
    CHECK( TryRead( { "--players", "0" } ).error() == "--players 0: a whole number from 1 to 64" );
    CHECK( TryRead( { "--frames", "many" } ).error() == "--frames many: a whole number of frames" );
    CHECK( TryRead( { "--join" } ).error() == "--join?" );
}

TEST_CASE( "The level to play is the one named, or the project's own" )
{
    AssetCatalog catalog;
    const AssetId first = AssetId::Generate();
    const AssetId second = AssetId::Generate();
    catalog.Add( first, *AssetPath::TryFrom( "levels/a.scene" ) );
    catalog.Add( second, *AssetPath::TryFrom( "levels/b.scene" ) );
    ProjectSettings settings;
    settings.mStartLevelId = first;
    PlayOptions options;
    CHECK( TryLevelToPlay( options, settings, catalog ) == first );
    options.mLevel = "levels/b.scene";
    CHECK( TryLevelToPlay( options, settings, catalog ) == second );
    options.mLevel = "levels/c.scene";
    CHECK( TryLevelToPlay( options, settings, catalog ).error() ==
           "--level levels/c.scene: no such level in the project" );
}
