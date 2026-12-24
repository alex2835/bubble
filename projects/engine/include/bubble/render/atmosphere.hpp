#pragma once
#include "bubble/types/math.hpp"
#include "bubble/types/number.hpp"

namespace bubble
{
// The air of a Sky with its atmosphere on, for what is worked out off the
// GPU: the same air as atmosphere.wgsl's.

// How much of the sun's light comes through it to the ground, by color, of
// what does with the sun overhead: 1 there, red as it goes down, none below
// the horizon. `up` is the sine of the sun's height.
vec3 SunThroughAir( f32 up, f32 haze );

// How many times brighter the sun overhead is above the air than under it.
vec3 SunAboveAir( f32 haze );

// How many times brighter the sky is drawn than it is: the eye gets used to
// the dusk, which would be black a few degrees after the sun is down.
f32 DuskGain( f32 up );
}
