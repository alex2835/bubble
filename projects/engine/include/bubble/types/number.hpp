#pragma once
#include <cmath>
#include <cstdint>
#include <limits>

namespace bubble
{
using i8 = std::int8_t;
using u8 = std::uint8_t;
using i16 = std::int16_t;
using u16 = std::uint16_t;
using i32 = std::int32_t;
using u32 = std::uint32_t;
using i64 = std::int64_t;
using u64 = std::uint64_t;
// Exactly float and double: std::float_t may be wider where the platform
// evaluates floats in a wider type.
using f32 = float;
using f64 = double;
// An address as a number: a handle kept where only numbers go.
using std::uintptr_t;

static_assert( sizeof( f32 ) == 4 and sizeof( f64 ) == 8 );

using std::abs;
using std::asin;
using std::atan2;
using std::ceil;
using std::cos;
using std::exp2;
using std::floor;
using std::fmod;
using std::isfinite;
using std::isnan;
using std::log2;
using std::numeric_limits;
using std::pow;
using std::round;
using std::sin;
using std::sqrt;
using std::tan;
}
