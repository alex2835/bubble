#pragma once
#include "bubble/types/containers.hpp"
#include "bubble/types/number.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
// The bytes of what an importer makes - a texture, a model -, and of what
// goes over a network, written and read the same everywhere: little-endian,
// whatever the machine.
class BinaryWriter
{
public:
    void U8( u8 value );
    void U16( u16 value );
    void U32( u32 value );
    void U64( u64 value );
    void F32( f32 value );
    void F64( f64 value );
    void Bytes( string_view bytes );
    void Bytes( span<const u8> bytes );
    // Its length first, then the text.
    void Text( string_view text );

    size_t Size() const { return mBytes.size(); }
    string Take() { return std::move( mBytes ); }

private:
    string mBytes;
};

// Reads from the front, refusing to go past the end: a read is nothing when
// the bytes run out, and so is every one after it. So the last of a run of
// reads having something says that all of them have.
class BinaryReader
{
public:
    explicit BinaryReader( string_view bytes ) : mBytes( bytes ) {}

    opt<u8> TryU8();
    opt<u16> TryU16();
    opt<u32> TryU32();
    opt<u64> TryU64();
    opt<f32> TryF32();
    opt<f64> TryF64();
    opt<string_view> TryBytes( u64 count );
    opt<string_view> TryText();
    // What is left, for a count that has to fit in it.
    u64 Left() const { return mShort ? 0 : mBytes.size() - mAt; }
    // All of them read, and none missing.
    bool AtEnd() const { return not mShort and mAt == mBytes.size(); }

private:
    bool HasMore( u64 count );
    // `count` bytes, the lowest first.
    opt<u64> TryBits( u32 count );

    string_view mBytes;
    size_t mAt = 0;
    bool mShort = false;
};
}
