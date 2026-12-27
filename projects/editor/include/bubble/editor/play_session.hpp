#pragma once
#include "bubble/editing/document.hpp"
#include "bubble/input/input.hpp"
#include "bubble/input/input_event.hpp"
#include "bubble/scripts/lua.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
class EditorProject;
class DocumentWorld;

// A game played from a scene's document, as bubble_runner plays a level: the
// scene copied into a document of its own - open in the workspace, active,
// shown, the tree's and the inspector's, edits to it lost with it - and a
// world of every module over the copy, stepped each frame, the project's
// actions coming from the player's input. The document it was played from
// is not touched; the session gone, the copy is closed and that document is
// active again.
class PlaySession
{
public:
    PlaySession( EditorProject& project, Document& source );
    ~PlaySession();
    PlaySession( const PlaySession& ) = delete;
    PlaySession& operator=( const PlaySession& ) = delete;

    Document& Played() { return mPlayed; }
    DocumentWorld& View();
    World& GetWorld();
    // What its tab says: the file it was played from.
    const string& Title() const { return mTitle; }

    // Each frame: the world's frame, what `elapsed` makes due - nothing
    // while it is paused.
    void Frame( f64 elapsed );
    // Between frames, before anything looks at the world: the level a script
    // asked for - game.load_level - read and played in the same document, a
    // world of its own over it, its history and selection gone. One that
    // does not read is logged, and the game goes on where it is.
    void LoadAskedLevel();
    // Where the game is shown, in the window's units: its screen, and what
    // the mouse's positions are made relative to.
    void SetScreen( vec2 corner, vec2 size );
    vec2 ScreenSize() const { return mSize; }
    // The player's input, as the platform polled it: the game's UI first,
    // then its actions.
    void Handle( const InputEvent& event );
    // The player turned away: what they held goes up, as if let go.
    void Release();

    // Held: an agent plays it by TryPlay, which steps it as it asks. The
    // editor gives it no frames and no input meanwhile, and it is silent.
    // Let go, it goes on as any other.
    void SetHeld( bool held );
    bool Held() const { return mHeld; }

    // Whether a player had it, or it ran by itself, for any of its time: an
    // agent cannot play it over then.
    bool PlayedByHand() const { return mPlayedByHand; }
    // This session's alone, as long as anybody keeps it.
    const Ref<const u8>& Token() const { return mToken; }

private:
    // Whether `event` is the mouse's while the game holds the cursor: its
    // UI goes without it.
    bool PointerHeld( const InputEvent& event );
    // A world of every module over the played document, the project's
    // actions its input.
    void StartWorld( const AssetId& levelId );

    EditorProject& mProject;
    string mTitle;
    Document& mPlayed;
    Input mInput;
    // The changes of the player's settings the input has.
    u64 mChangesApplied = 0;
    vec2 mCorner{ 0.0f };
    vec2 mSize{ 1280.0f, 720.0f };
    // What went down through Handle and has not come up: Release lets it go.
    vector<Key> mKeysDown;
    vector<MouseButton> mButtonsDown;
    bool mHeld = false;
    bool mPlayedByHand = false;
    Ref<const u8> mToken = CreateRef<const u8>( u8{ 0 } );
};

// A value of a script's as a person reads it: a number short, a vector's
// three, a table by how many it has.
string LiveText( const LuaValue& value );
// What an entity's script has in `self` now, by name.
vector<pair<string, string>> LiveSelf( World& world, Entity entity );
// One of it, a table's entry by the keys after - and of a table, or of self
// whole with no keys, every entry -; the error says what is not there.
expected<string, string> TryLiveSelf( World& world, Entity entity, span<const string> keys );
}
