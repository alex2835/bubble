#pragma once
#include "bubble/types/containers.hpp"
#include "bubble/types/filesystem.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/types/stream.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
// A built game's data in one file, by name: what its assets were imported
// into, its levels and prefabs, its settings. Written by the build
// (bubble/import/game_build.hpp), read by the game (bubble_game).
class GamePak
{
public:
    // The names and where each is are read here, the rest as it is asked
    // for. A file that is no pak, of another version or cut short is the
    // error.
    static expected<GamePak, string> TryOpen( const OsPath& file );

    bool Has( string_view name ) const { return mEntries->contains( string( name ) ); }
    // From any thread.
    expected<string, string> TryRead( string_view name ) const;
    size_t Count() const { return mEntries->size(); }

private:
    struct Entry
    {
        u64 mAt = 0;
        u64 mSize = 0;
    };

    GamePak() = default;

    OsPath mFile;
    // Shared by its copies: the registry's reads hold one.
    Ref<const hmap<string, Entry>> mEntries;
};

// Writes one, an entry at a time, so none but the one being added is in
// memory. The file takes its place when it is finished: a build cut short
// leaves the game that was there.
class GamePakWriter
{
public:
    static expected<GamePakWriter, string> TryCreate( OsPath file );

    // A name added already is a logic_error.
    expected<void, string> TryAdd( string_view name, string_view bytes );
    // Its size in bytes. Nothing is added after.
    expected<u64, string> TryFinish();

private:
    GamePakWriter() = default;

    OsPath mFile;
    OsPath mPart;
    ofstream mOut;
    u64 mAt = 0;
    vector<tuple<string, u64, u64>> mEntries;
    hset<string> mNames;
};
}
