// Bytes the same on every machine: what the import cache and the network
// are written in.
#include "bubble/data/binary.hpp"
#include <doctest.h>

using namespace bubble;

TEST_CASE( "Numbers and texts are read back as they were written, the lowest byte first" )
{
    BinaryWriter writer;
    writer.U8( 200 );
    writer.U16( 0x1234 );
    writer.U32( 0xdeadbeef );
    writer.U64( 0x0102030405060708ull );
    writer.F32( -1.5f );
    writer.F64( 0.1 );
    writer.Text( "duck" );
    CHECK( writer.Size() == 1 + 2 + 4 + 8 + 4 + 8 + 4 + 4 );
    const string bytes = writer.Take();
    CHECK( bytes.substr( 1, 6 ) == "\x34\x12\xef\xbe\xad\xde" );

    BinaryReader reader( bytes );
    CHECK( reader.TryU8() == 200 );
    CHECK( reader.TryU16() == 0x1234 );
    CHECK( reader.TryU32() == 0xdeadbeef );
    CHECK( reader.TryU64() == 0x0102030405060708ull );
    CHECK( reader.TryF32() == -1.5f );
    CHECK( reader.TryF64() == 0.1 );
    CHECK( reader.TryText() == "duck" );
    CHECK( reader.Left() == 0 );
}

TEST_CASE( "Bytes cut short give nothing, and nothing after that either" )
{
    BinaryReader reader( "\x01\x02\x03" );
    CHECK( reader.TryU8() == 1 );
    CHECK_FALSE( reader.TryU32() );
    CHECK_FALSE( reader.TryU8() );
    CHECK_FALSE( reader.TryBytes( 0 ) );
    CHECK( reader.Left() == 0 );
    CHECK_FALSE( reader.AtEnd() );
    // A length longer than what is there, with bytes after it that would
    // read as a text.
    BinaryReader texts( "\x04\x02\x03\x04\x01\x00\x00\x00y"sv );
    CHECK_FALSE( texts.TryText() );
    CHECK_FALSE( texts.TryText() );
}
