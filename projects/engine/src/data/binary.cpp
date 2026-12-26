#include "bubble/data/binary.hpp"

namespace bubble
{
namespace
{
template <typename T>
void Append( string& bytes, T value )
{
    for ( u32 at = 0; at < sizeof( T ); ++at )
        bytes.push_back( static_cast<char>( ( u64{ value } >> ( 8 * at ) ) & 0xff ) );
}
}

void BinaryWriter::U8( u8 value )
{
    Append( mBytes, value );
}

void BinaryWriter::U16( u16 value )
{
    Append( mBytes, value );
}

void BinaryWriter::U32( u32 value )
{
    Append( mBytes, value );
}

void BinaryWriter::U64( u64 value )
{
    Append( mBytes, value );
}

void BinaryWriter::F64( f64 value )
{
    U64( bit_cast<u64>( value ) );
}

void BinaryWriter::F32( f32 value )
{
    U32( bit_cast<u32>( value ) );
}

void BinaryWriter::Bytes( string_view bytes )
{
    mBytes.append( bytes );
}

void BinaryWriter::Bytes( span<const u8> bytes )
{
    mBytes.append( bytes.begin(), bytes.end() );
}

void BinaryWriter::Text( string_view text )
{
    U32( static_cast<u32>( text.size() ) );
    Bytes( text );
}

bool BinaryReader::HasMore( u64 count )
{
    mShort = mShort or Left() < count;
    return not mShort;
}

opt<u64> BinaryReader::TryBits( u32 count )
{
    if ( not HasMore( count ) )
        return nullopt;
    u64 value = 0;
    for ( u32 i = 0; i < count; ++i )
        value |= u64{ static_cast<u8>( mBytes[mAt + i] ) } << ( 8 * i );
    mAt += count;
    return value;
}

opt<u8> BinaryReader::TryU8()
{
    return TryBits( 1 ).transform( []( u64 bits ) { return static_cast<u8>( bits ); } );
}

opt<u16> BinaryReader::TryU16()
{
    return TryBits( 2 ).transform( []( u64 bits ) { return static_cast<u16>( bits ); } );
}

opt<u32> BinaryReader::TryU32()
{
    return TryBits( 4 ).transform( []( u64 bits ) { return static_cast<u32>( bits ); } );
}

opt<u64> BinaryReader::TryU64()
{
    return TryBits( 8 );
}

opt<f64> BinaryReader::TryF64()
{
    return TryU64().transform( []( u64 bits ) { return bit_cast<f64>( bits ); } );
}

opt<f32> BinaryReader::TryF32()
{
    const auto bitsMaybe = TryU32();
    if ( not bitsMaybe )
        return nullopt;
    return bit_cast<f32>( *bitsMaybe );
}

opt<string_view> BinaryReader::TryBytes( u64 count )
{
    if ( not HasMore( count ) )
        return nullopt;
    const string_view taken = mBytes.substr( mAt, static_cast<size_t>( count ) );
    mAt += static_cast<size_t>( count );
    return taken;
}

opt<string_view> BinaryReader::TryText()
{
    const auto lengthMaybe = TryU32();
    if ( not lengthMaybe )
        return nullopt;
    return TryBytes( *lengthMaybe );
}
}
