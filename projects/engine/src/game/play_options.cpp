#include "bubble/game/play_options.hpp"
#include "bubble/core/asset_path.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/format.hpp"

namespace bubble
{
namespace
{
template <typename Int>
expected<Int, string> TryWhole( string_view option, string_view value, Int low, Int high )
{
    const auto numberMaybe = TryParse<Int>( value );
    if ( not numberMaybe or *numberMaybe < low or *numberMaybe > high )
        return unexpected( format( "{} {}: a whole number from {} to {}", option, value, low, high ) );
    return *numberMaybe;
}
}

expected<bool, string> TryTakePlayOption( PlayOptions& options, int argc, const char* const* argv, int& at )
{
    using Play = PlayOptions::Play;
    const string_view option( argv[at] );
    if ( option == "--timings" )
    {
        options.mTimings = true;
        return true;
    }
    if ( option == "--server" or option == "--host" )
    {
        options.mPlay = option == "--server" ? Play::Serve : Play::Host;
        return true;
    }
    const array<string_view, 7> valued{
        "--frames", "--screenshot", "--level", "--join", "--port", "--players", "--name"
    };
    if ( ranges::find( valued, option ) == valued.end() or at + 1 >= argc )
        return false;
    const string_view value( argv[++at] );
    if ( option == "--screenshot" )
        options.mScreenshot = value;
    else if ( option == "--level" )
        options.mLevel = value;
    else if ( option == "--name" )
        options.mServer.mName = value;
    else if ( option == "--join" )
    {
        options.mPlay = Play::Join;
        options.mAddress = value;
    }
    else if ( option == "--frames" )
    {
        const auto framesMaybe = TryParse<u64>( value );
        if ( not framesMaybe )
            return unexpected( format( "--frames {}: a whole number of frames", value ) );
        options.mFramesMaybe = *framesMaybe;
    }
    else if ( option == "--port" )
    {
        const auto portMaybe = TryWhole<u16>( option, value, 1, 65535 );
        if ( not portMaybe )
            return unexpected( portMaybe.error() );
        options.mServer.mPort = *portMaybe;
    }
    else
    {
        const auto playersMaybe = TryWhole<u32>( option, value, 1, 64 );
        if ( not playersMaybe )
            return unexpected( playersMaybe.error() );
        options.mServer.mMostPlayers = *playersMaybe;
    }
    return true;
}

expected<AssetId, string> TryLevelToPlay( const PlayOptions& options,
                                          const ProjectSettings& settings,
                                          const AssetCatalog& catalog )
{
    if ( options.mLevel.empty() )
    {
        if ( const auto levelMaybe = settings.TryStartLevel( catalog ) )
            return *levelMaybe;
        return unexpected( format( "{}: start_level: no such level in the project", cProjectFile ) );
    }
    const auto pathMaybe = AssetPath::TryFrom( options.mLevel );
    if ( not pathMaybe )
        return unexpected( format( "--level {}: {}", options.mLevel, pathMaybe.error() ) );
    const auto levelMaybe = catalog.TryIdOf( *pathMaybe );
    if ( not levelMaybe )
        return unexpected( format( "--level {}: no such level in the project", options.mLevel ) );
    return *levelMaybe;
}
}
