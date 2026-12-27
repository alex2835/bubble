#pragma once
#include "bubble/import/project_assets.hpp"
#include "bubble/scene/component_types.hpp"
#include "bubble/types/filesystem.hpp"

namespace bubble
{
// A project made into a game that plays without the engine's tools: a folder
// with its executable - bubble_game under the game's name -, game.pak - what
// its sources were imported into, no source among them -, and the licenses
// of what it is built on.

struct GamePakBuild
{
    size_t mAssets = 0;
    size_t mLevels = 0;
    // In bytes.
    u64 mSize = 0;
};

// The project's data into the pak `file`. Every asset goes in, used by a
// level or not: a script may ask for any. The project is refreshed first;
// a source that does not import, a level that does not load, no start level
// are the error, all of them, a line each: a game is not built with holes.
expected<GamePakBuild, string> TryBuildGamePak( ProjectAssets& project,
                                                const ComponentTypes& componentTypes,
                                                const OsPath& file );

// What plays the game.
enum class GameTarget : u8
{
    // This system: an executable.
    Desktop,
    // A browser: a page, index.html, for any web server to hand out. The
    // engine built with the web preset is in it.
    Web,
};

struct GameBuild
{
    OsPath mFolder;
    // What starts it: the executable, or the page.
    OsPath mExecutable;
    GamePakBuild mPak;
    // What to know before giving it away.
    vector<string> mWarnings;

    // For whoever built it: where it is, how much is in it, how large it is.
    string Describe() const;
};

// The whole game into `folder`, made if it is not there, what a build before
// left in it replaced. `tools` is the folder of the engine's own programs,
// bubble_game among them (Platform::ExecutableFolder); the web's is in its
// folder `web`, or where the web preset builds it beside this build.
expected<GameBuild, string> TryBuildGame( ProjectAssets& project,
                                          const ComponentTypes& componentTypes,
                                          const OsPath& tools,
                                          const OsPath& folder,
                                          GameTarget target = GameTarget::Desktop );

// Where a project's game goes when nobody says: .bubble/game, the web's
// .bubble/game_web, out of git and of the scan's sight.
OsPath GameFolderOf( const OsPath& projectRoot, GameTarget target = GameTarget::Desktop );

// The game's name as a file may be called: "Кто там?" is "Кто там".
string GameFileName( string_view name );
}
