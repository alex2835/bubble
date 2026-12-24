#include "bubble/game/game_manifest.hpp"
#include "bubble/data/json.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"

namespace bubble
{
string WriteGameManifest( const GameManifest& manifest )
{
    Json::Object assets;
    for ( const AssetPath& path : manifest.mCatalog.Paths() )
        assets.push_back(
            Json::Member{ .mKey = manifest.mCatalog.TryIdOf( path )->ToString(), .mValue = path.String() } );
    Json::Object aliases;
    for ( const auto& [alias, folder] : manifest.mAliases )
        aliases.push_back( Json::Member{ .mKey = alias, .mValue = folder } );
    // The same game twice is the same bytes twice.
    ranges::sort( aliases, {}, &Json::Member::mKey );
    return Json( Json::Object{ Json::Member{ .mKey = "assets", .mValue = std::move( assets ) },
                               Json::Member{ .mKey = "aliases", .mValue = std::move( aliases ) } } )
        .Write();
}

expected<GameManifest, string> TryReadGameManifest( string_view text )
{
    const auto fileMaybe = Json::TryParse( text );
    if ( not fileMaybe )
        return unexpected( format( "{}:{}", cGameManifest, fileMaybe.error() ) );
    const auto broken = [] { return unexpected( format( "{}: not a game's: build it again", cGameManifest ) ); };
    const auto assetsMaybe = fileMaybe->TryFind( "assets" );
    const auto aliasesMaybe = fileMaybe->TryFind( "aliases" );
    if ( not assetsMaybe or not assetsMaybe->Is<Json::Object>() or not aliasesMaybe or
         not aliasesMaybe->Is<Json::Object>() )
        return broken();
    GameManifest manifest;
    for ( const Json::Member& asset : *assetsMaybe->TryAs<Json::Object>() )
    {
        const auto idMaybe = AssetId::TryParse( asset.mKey );
        const auto textMaybe = asset.mValue.TryAs<string>();
        const auto pathMaybe = AssetPath::TryFrom( textMaybe ? *textMaybe : string() );
        if ( not idMaybe or not pathMaybe or manifest.mCatalog.TryPathOf( *idMaybe ) or
             manifest.mCatalog.TryIdOf( *pathMaybe ) )
            return broken();
        manifest.mCatalog.Add( *idMaybe, *pathMaybe );
    }
    for ( const Json::Member& alias : *aliasesMaybe->TryAs<Json::Object>() )
    {
        const auto folderMaybe = alias.mValue.TryAs<string>();
        if ( not folderMaybe )
            return broken();
        manifest.mAliases.emplace( alias.mKey, *folderMaybe );
    }
    return manifest;
}
}
