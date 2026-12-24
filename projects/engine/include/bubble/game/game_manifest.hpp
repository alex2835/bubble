#pragma once
#include "bubble/assets/asset_catalog.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
// What a built game knows of its project besides the settings in its
// project.bubble: which asset is at which path, and the aliases its scripts
// require libraries by. In the pak (game_pak.hpp) beside project.bubble, the
// levels and prefabs by their paths, and what was imported, by ImportedPath.
struct GameManifest
{
    AssetCatalog mCatalog;
    hmap<string, string> mAliases;
};

constexpr string_view cGameManifest = "game.json";
// The pak's own name, beside the game's executable.
constexpr string_view cGamePakFile = "game.pak";

string WriteGameManifest( const GameManifest& manifest );
expected<GameManifest, string> TryReadGameManifest( string_view text );
}
