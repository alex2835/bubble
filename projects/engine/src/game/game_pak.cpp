#include "bubble/game/game_pak.hpp"
#include "bubble/core/utf8.hpp"
#include "bubble/data/binary.hpp"
#include "bubble/types/format.hpp"

// The entries' bytes one after another, then the table of them, then where
// the table starts and the mark again: a file cut short has no mark at its
// end.
namespace bubble
{
namespace
{
constexpr string_view cMark = "BPAK";
constexpr u32 cVersion = 1;
constexpr u64 cHeadSize = 8;
constexpr u64 cTailSize = 12;

void WriteU64( BinaryWriter& out, u64 value )
{
    out.U32( static_cast<u32>( value ) );
    out.U32( static_cast<u32>( value >> 32 ) );
}

opt<u64> TryU64( BinaryReader& in )
{
    const auto lowMaybe = in.TryU32();
    const auto highMaybe = in.TryU32();
    if ( not highMaybe )
        return nullopt;
    return u64{ *highMaybe } << 32 | *lowMaybe;
}

// `size` bytes from `at`; fewer when the file has no more.
string ReadAt( ifstream& in, u64 at, u64 size )
{
    string bytes( static_cast<size_t>( size ), '\0' );
    in.seekg( static_cast<streamoff>( at ) );
    in.read( bytes.data(), static_cast<streamsize>( size ) );
    bytes.resize( static_cast<size_t>( in.gcount() ) );
    return bytes;
}
}

expected<GamePak, string> GamePak::TryOpen( const OsPath& file )
{
    const string name = PathToUtf8( file );
    error_code error;
    const u64 size = fs::file_size( file, error );
    ifstream in( file, ios::binary );
    if ( error or not in )
        return unexpected( format( "{}: cannot be read", name ) );
    const auto broken = [&] { return unexpected( format( "{}: cut short or not a game's data", name ) ); };
    if ( size < cHeadSize + cTailSize )
        return broken();
    const string head = ReadAt( in, 0, cHeadSize );
    BinaryReader headReader( head );
    if ( headReader.TryBytes( cMark.size() ) != opt<string_view>( cMark ) )
        return broken();
    if ( const auto versionMaybe = headReader.TryU32(); versionMaybe != opt<u32>( cVersion ) )
        return unexpected( format( "{}: of version {}, this game reads {}: build it again", name,
                                   versionMaybe.value_or( 0 ), cVersion ) );
    const string tail = ReadAt( in, size - cTailSize, cTailSize );
    BinaryReader tailReader( tail );
    const auto tableAtMaybe = TryU64( tailReader );
    if ( not tableAtMaybe or tailReader.TryBytes( cMark.size() ) != opt<string_view>( cMark ) or
         *tableAtMaybe < cHeadSize or *tableAtMaybe > size - cTailSize )
        return broken();

    const string table = ReadAt( in, *tableAtMaybe, size - cTailSize - *tableAtMaybe );
    BinaryReader reader( table );
    const auto countMaybe = reader.TryU32();
    if ( not countMaybe )
        return broken();
    auto entries = CreateRef<hmap<string, Entry>>();
    for ( u32 i = 0; i < *countMaybe; ++i )
    {
        const auto entryMaybe = reader.TryText();
        const auto atMaybe = entryMaybe ? TryU64( reader ) : nullopt;
        const auto bytesMaybe = atMaybe ? TryU64( reader ) : nullopt;
        if ( not bytesMaybe or *atMaybe > *tableAtMaybe or *bytesMaybe > *tableAtMaybe - *atMaybe )
            return broken();
        entries->emplace( string( *entryMaybe ), Entry{ .mAt = *atMaybe, .mSize = *bytesMaybe } );
    }
    GamePak pak;
    pak.mFile = file;
    pak.mEntries = std::move( entries );
    return pak;
}

expected<string, string> GamePak::TryRead( string_view name ) const
{
    const auto found = mEntries->find( string( name ) );
    if ( found == mEntries->end() )
        return unexpected( format( "no {} in {}", name, PathToUtf8( mFile.filename() ) ) );
    // Its own stream: reads come from several threads.
    ifstream in( mFile, ios::binary );
    string bytes = in ? ReadAt( in, found->second.mAt, found->second.mSize ) : string();
    if ( bytes.size() != found->second.mSize )
        return unexpected( format( "{}: {} cannot be read", PathToUtf8( mFile ), name ) );
    return bytes;
}

expected<GamePakWriter, string> GamePakWriter::TryCreate( OsPath file )
{
    GamePakWriter writer;
    writer.mPart = file;
    writer.mPart += ".part";
    writer.mFile = std::move( file );
    writer.mOut.open( writer.mPart, ios::binary | ios::trunc );
    BinaryWriter head;
    head.Bytes( cMark );
    head.U32( cVersion );
    writer.mOut << head.Take();
    if ( not writer.mOut )
        return unexpected( format( "{}: cannot be written", PathToUtf8( writer.mPart ) ) );
    writer.mAt = cHeadSize;
    return writer;
}

expected<void, string> GamePakWriter::TryAdd( string_view name, string_view bytes )
{
    if ( not mNames.emplace( name ).second )
        throw logic_error( format( "GamePakWriter::TryAdd: {} is there already", name ) );
    mOut.write( bytes.data(), static_cast<streamsize>( bytes.size() ) );
    if ( not mOut )
        return unexpected( format( "{}: cannot be written: is the disk full?", PathToUtf8( mPart ) ) );
    mEntries.emplace_back( string( name ), mAt, bytes.size() );
    mAt += bytes.size();
    return {};
}

expected<u64, string> GamePakWriter::TryFinish()
{
    BinaryWriter table;
    table.U32( static_cast<u32>( mEntries.size() ) );
    for ( const auto& [name, at, size] : mEntries )
    {
        table.Text( name );
        WriteU64( table, at );
        WriteU64( table, size );
    }
    WriteU64( table, mAt );
    table.Bytes( cMark );
    const string bytes = table.Take();
    mOut << bytes;
    mOut.close();
    error_code error;
    if ( mOut )
        fs::rename( mPart, mFile, error );
    if ( not mOut or error )
        return unexpected(
            format( "{}: cannot be written: is the game running, or the disk full?", PathToUtf8( mFile ) ) );
    return mAt + bytes.size();
}
}
