#pragma once
#include "bubble/core/log.hpp"
#include "bubble/data/json.hpp"
#include "bubble/editor/editor_mcp.hpp"
#include "bubble/input/controls.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/types/variant.hpp"

// The game played by an agent: what a player would press laid out in time,
// the game run through it as fast as the machine goes - fixed steps, so the
// same orders play the same game -, and what came of it told: values that
// were watched, the log, pictures. Between orders the game is held.
namespace bubble
{
class EditorProject;
class Gpu;
class PlaySession;
class Renderer;
class World;

// Something a player does, `mAt` seconds after the order begins, for `mFor`
// seconds.
struct PlayInput
{
    // An action of the project's held, by the first of its bindings that
    // can: 1, or -1 for the other side of an axis. One bound to the mouse's
    // move - a camera's turn - gets `mValue` in all over that time, as the
    // script reads it.
    struct Hold
    {
        string mAction;
        f32 mValue = 1;
    };
    // A key held, by its snake_case name.
    struct Press
    {
        Key mKey = Key::Unknown;
    };
    // The left button pressed and let go on an element of the game's UI, or
    // at a place on its screen: shares of it, from the top left.
    struct Click
    {
        variant<string, vec2> mPlace;
    };
    // Letters typed into the ui_input that has the focus.
    struct Type
    {
        string mText;
    };

    f64 mAt = 0;
    f64 mFor = 0.1;
    variant<Hold, Press, Click, Type> mWhat;
};

// Where a picture is taken from instead of the game's camera: beside an
// entity wherever it goes, in meters along the world's axes.
struct PlayEye
{
    string mEntity;
    vec3 mFrom{ 0.0f, 2.0f, 5.0f };
    // What it looks at, from the entity too.
    vec3 mTo{ 0.0f, 1.0f, 0.0f };
};

struct PlayOrder
{
    // The game begun anew, or begun at all when none plays.
    bool mRestart = false;
    // Back to the moment kept under this name first.
    string mFrom;
    // What the game is at the end kept under this name.
    string mKeep;
    f64 mSeconds = 1;
    vector<PlayInput> mInputs;
    // "/player transform.position", "/player world_position",
    // "/player self.health", "/player self".
    vector<string> mWatch;
    // Seconds between the values watched; a tenth of the time when left out.
    opt<f64> mEveryMaybe;
    // When pictures are taken.
    vector<f64> mPictures;
    opt<PlayEye> mEyeMaybe;
};

struct PlayReport
{
    struct Sample
    {
        f64 mAt = 0;
        // One for each of the order's mWatch.
        vector<string> mValues;
    };
    struct Said
    {
        f64 mAt = 0;
        LogLevel mLevel = LogLevel::Info;
        string mText;
        // In a row.
        u32 mTimes = 1;
    };
    struct Picture
    {
        f64 mAt = 0;
        expected<Rgba8Picture, string> mPictureMaybe;
    };

    string mLevel;
    // Played by this order, and since the level began.
    f64 mPlayed = 0;
    f64 mAge = 0;
    // Why it ended early; empty when it did not.
    string mStopped;
    // The game's own pause is on: its steps stood.
    bool mPaused = false;
    vector<Sample> mSamples;
    vector<Said> mSaid;
    vector<Picture> mPictures;
};

// The game's world as it stands drawn, through `eyeMaybe` or the game's own
// camera with its UI over it.
using TakePlayPicture = function<expected<Rgba8Picture, string>( World& world, opt<RenderCamera> eyeMaybe )>;

// Plays the shown scene's game as it is ordered, and remembers what it
// played: to go back to a moment is to begin the game anew and play it all
// over, unseen. So everything is as it was - scripts' libraries and their
// coroutines too, which no snapshot has -, and a level or a script changed
// since is tried with the same input.
class AgentPlayer
{
public:
    explicit AgentPlayer( EditorProject& project ) : mProject( project ) {}

    // An order that makes no sense is an error and plays nothing; what goes
    // wrong on the way ends it early and is the report's.
    expected<PlayReport, string> TryPlay( const PlayOrder& order, const TakePlayPicture& picture );

private:
    // An order played, as much of it as was.
    struct Past
    {
        vector<PlayInput> mInputs;
        f64 mSeconds = 0;
        i64 mFrames = 0;
        vec2 mScreen{ 0.0f };
    };
    struct Kept
    {
        string mName;
        // The scene the game was begun from.
        string mScene;
        vector<Past> mPast;
    };

    // The game begun, gone back or gone on with: held, everything in it read.
    expected<void, string> TryBegin( const PlayOrder& order, chrono::steady_clock::time_point since );
    expected<void, string> TryReplay( const Kept& kept, chrono::steady_clock::time_point since );

    EditorProject& mProject;
    // The game's own, by its token: another begun by somebody else has none.
    vector<Past> mPast;
    string mScene;
    Ref<const u8> mToken;
    vector<Kept> mKept;
};

// Pictures by the editor's renderer, `longest` across at most: each waits
// until everything it shows is there.
TakePlayPicture PlayPictures( EditorProject& project, Gpu& gpu, Renderer& renderer, i32 longest );

// The order as the tool's JSON has it; the error names the argument.
expected<PlayOrder, string> TryPlayOrder( const Json& args );
// What an agent reads of it.
string Describe( const PlayReport& report, const PlayOrder& order );
}
