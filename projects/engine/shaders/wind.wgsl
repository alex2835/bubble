// The level's wind, for whatever it moves: grass, and what materials say
// sways. Built into every module that has the frame, a game's materials among
// them: its names are not ones they would have.

struct Wind
{
    // The way it blows in the world's X and Z, and how far its gusts have
    // come.
    way: vec2f,
    travel: vec2f,
    // 0 when the air is still.
    strength: f32,
    // How much of it is gusts, and how far one is from the next, in meters.
    gusts: f32,
    gust_size: f32,
    // Seconds, for the trembling.
    time: f32,
}

// Four numbers from 0 to 1 that look like nothing of the two they come of
// (Jarzynski and Olano's pcg).
fn wind_random( a: u32, b: u32 ) -> vec4f
{
    var v = vec4u( a, b, a ^ 0x9e3779b9u, b + 0x7f4a7c15u ) * 1664525u + 1013904223u;
    v += v.yzxy * v.wxyz;
    v ^= v >> vec4u( 16u );
    v += v.yzxy * v.wxyz;
    return vec4f( v >> vec4u( 8u ) ) / 16777216.0;
}

fn wind_noise( p: vec2f ) -> f32
{
    let cell = floor( p );
    let f = p - cell;
    let s = f * f * ( 3.0 - 2.0 * f );
    let i = vec2i( cell );
    let a = wind_random( bitcast<u32>( i.x ), bitcast<u32>( i.y ) ).x;
    let b = wind_random( bitcast<u32>( i.x + 1 ), bitcast<u32>( i.y ) ).x;
    let c = wind_random( bitcast<u32>( i.x ), bitcast<u32>( i.y + 1 ) ).x;
    let d = wind_random( bitcast<u32>( i.x + 1 ), bitcast<u32>( i.y + 1 ) ).x;
    return mix( mix( a, b, s.x ), mix( c, d, s.x ), s.y );
}

// How much of a gust is over a place, 0 to 1: fronts across the wind, not
// quite straight, in trains that come and go, all moving along it.
fn gust_at( wind: Wind, place: vec2f ) -> f32
{
    let from_wind = place - wind.travel;
    let along = dot( from_wind, wind.way );
    let across = dot( from_wind, vec2f( -wind.way.y, wind.way.x ) );
    let size = wind.gust_size;
    let bent = wind_noise( vec2f( along, across * 0.6 ) / ( size * 1.7 ) ) * 1.6;
    let wave = 0.5 + 0.5 * sin( 6.2831853 * ( along / size + bent ) );
    // It comes at once and goes slowly.
    let front = wave * wave * ( 0.6 + 0.4 * wave );
    let train = smoothstep( 0.2, 0.7, wind_noise( vec2f( along * 0.45, across * 0.8 ) / ( size * 2.0 ) + 37.0 ) );
    return front * train;
}

// How hard it blows under that much of a gust.
fn wind_push( wind: Wind, gust: f32 ) -> f32
{
    return wind.strength * ( 1.0 - wind.gusts + wind.gusts * gust * 2.2 );
}

// Where the wind has a point of something that stands at `root`. `bends` is
// the object's, as its material has it: in its second part how far the whole
// of it leans, in its third how its leaves tremble.
fn swayed( wind: Wind, world: vec3f, root: vec3f, bends: u32 ) -> vec3f
{
    let much = unpack4x8unorm( bends );
    if ( wind.strength <= 0.0 || much.y + much.z <= 0.0 )
    {
        return world;
    }
    let height = max( world.y - root.y, 0.0 );
    let push = wind_push( wind, gust_at( wind, root.xz ) );
    // Each rocks by itself.
    let own = dot( root.xz, vec2f( 0.71, 1.33 ) );
    let rock = vec2f( 1.0 + 0.35 * sin( wind.time * 1.7 + own ), 0.3 * sin( wind.time * 1.3 + own * 1.7 ) );
    let lean = much.y * push * 0.3 * height * height / ( height + 1.0 );
    let across = vec2f( -wind.way.y, wind.way.x );
    let aside = ( wind.way * rock.x + across * rock.y ) * lean;
    // As long as it was: what goes aside comes down.
    var there = world + vec3f( aside.x, -dot( aside, aside ) / ( 2.0 * max( height, 0.5 ) ), aside.y );

    let shaking = much.z * ( 0.015 * min( wind.strength * 4.0, 1.0 ) + 0.06 * push ) * min( height, 1.0 );
    let t = wind.time * 6.0;
    there += shaking * vec3f( sin( t + dot( world, vec3f( 5.1, 3.3, 4.7 ) ) ),
                              0.6 * sin( t * 0.83 + dot( world, vec3f( 3.7, 5.9, 2.9 ) ) ),
                              sin( t * 1.11 + dot( world, vec3f( 4.3, 2.7, 6.1 ) ) ) );
    return there;
}
