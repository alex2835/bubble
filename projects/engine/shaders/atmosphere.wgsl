// The air over the world as the sun lights it, worked out into textures the
// sky looks its color up in (sky.wgsl) - after Hillaire, A Scalable and
// Production Ready Sky and Atmosphere Rendering Technique. Three passes:
// how much light comes through the air to a height from a direction, how much
// of it goes on from one bit of air to another, and the sky as it is seen
// from the ground, of a sun of brightness 1. Lengths are kilometers.

struct Air
{
    // The sine of how high the sun is.
    sun_up: f32,
    // Dust and drops in it: 1 a clear day.
    haze: f32,
}

@group( 0 ) @binding( 0 ) var<uniform> air: Air;
@group( 0 ) @binding( 1 ) var air_sampler: sampler;
@group( 0 ) @binding( 2 ) var through_map: texture_2d<f32>;
@group( 0 ) @binding( 3 ) var again_map: texture_2d<f32>;

const pi = 3.14159265;
// Kept in step with atmosphere.cpp.
const ground = 6360.0;
const top = 6460.0;
const small_scattering = vec3f( 0.005802, 0.013558, 0.0331 );
const dust_scattering = 0.003996;
const dust_absorption = 0.000444;
const ozone_absorption = vec3f( 0.00065, 0.001881, 0.000085 );
// How much of the light on it the ground sends back.
const ground_albedo = 0.3;
// Where the eye is over the ground: high enough for the horizon to be even.
const eye = 0.2;

struct Varyings
{
    @builtin( position ) position: vec4f,
    @location( 0 ) uv: vec2f,
}

// One triangle over the whole target.
@vertex
fn vs_main( @builtin( vertex_index ) index: u32 ) -> Varyings
{
    let corner = vec2f( f32( ( index << 1u ) & 2u ), f32( index & 2u ) );
    var out: Varyings;
    out.position = vec4f( corner * 2.0 - 1.0, 0.0, 1.0 );
    out.uv = vec2f( corner.x, 1.0 - corner.y );
    return out;
}

// What a kilometer of air does to light at a height.
struct Medium
{
    // By its own particles, blue the most.
    small: vec3f,
    // By dust, every color alike, mostly onwards.
    dust: f32,
    // All it takes out of a ray, scattered or kept.
    extinction: vec3f,
}

fn medium_at( height: f32 ) -> Medium
{
    let h = max( height, 0.0 );
    var out: Medium;
    out.small = small_scattering * exp( -h / 8.0 );
    let dust = exp( -h / 1.2 ) * air.haze;
    out.dust = dust_scattering * dust;
    out.extinction = out.small + out.dust + dust_absorption * dust +
                     ozone_absorption * max( 1.0 - abs( h - 25.0 ) / 15.0, 0.0 );
    return out;
}

// How far along a ray a ball about the origin is left, or entered from
// outside; -1 when it misses it.
fn to_ball( from_point: vec3f, direction: vec3f, radius: f32 ) -> f32
{
    let b = dot( from_point, direction );
    let c = dot( from_point, from_point ) - radius * radius;
    let d = b * b - c;
    if ( ( c > 0.0 && b > 0.0 ) || d < 0.0 )
    {
        return -1.0;
    }
    if ( c > 0.0 )
    {
        return -b - sqrt( d );
    }
    return -b + sqrt( d );
}

// The maps go by the sine of the light's height, and by the height.
fn map_uv( up: f32, height: f32 ) -> vec2f
{
    return vec2f( up * 0.5 + 0.5, saturate( height / ( top - ground ) ) );
}

@fragment
fn fs_through( in: Varyings ) -> @location( 0 ) vec4f
{
    let up = in.uv.x * 2.0 - 1.0;
    let start = vec3f( 0.0, ground + in.uv.y * ( top - ground ), 0.0 );
    let direction = vec3f( sqrt( max( 1.0 - up * up, 0.0 ) ), up, 0.0 );
    if ( to_ball( start, direction, ground ) > 0.0 )
    {
        return vec4f( 0.0, 0.0, 0.0, 1.0 );
    }
    let distance = to_ball( start, direction, top );
    const steps = 40u;
    var depth = vec3f( 0.0 );
    for ( var i = 0u; i < steps; i++ )
    {
        let there = start + direction * distance * ( f32( i ) + 0.5 ) / f32( steps );
        depth += medium_at( length( there ) - ground ).extinction;
    }
    return vec4f( exp( -depth * max( distance, 0.0 ) / f32( steps ) ), 1.0 );
}

fn light_through( there: vec3f, to_sun: vec3f ) -> vec3f
{
    let radius = length( there );
    return textureSampleLevel( through_map, air_sampler, map_uv( dot( there / radius, to_sun ), radius - ground ), 0.0 )
        .rgb;
}

// The light that comes to a point after more than one turn, of every order
// at once, from the sun of brightness 1.
@fragment
fn fs_again( in: Varyings ) -> @location( 0 ) vec4f
{
    let up = in.uv.x * 2.0 - 1.0;
    let to_sun = vec3f( sqrt( max( 1.0 - up * up, 0.0 ) ), up, 0.0 );
    let start = vec3f( 0.0, ground + max( in.uv.y * ( top - ground ), 0.01 ), 0.0 );
    const across = 8u;
    const steps = 20u;
    var second = vec3f( 0.0 );
    var onwards = vec3f( 0.0 );
    for ( var ray = 0u; ray < across * across; ray++ )
    {
        let y = 1.0 - 2.0 * ( f32( ray / across ) + 0.5 ) / f32( across );
        let turn = 2.0 * pi * ( f32( ray % across ) + 0.5 ) / f32( across );
        let side = sqrt( 1.0 - y * y );
        let direction = vec3f( side * cos( turn ), y, side * sin( turn ) );
        let to_ground = to_ball( start, direction, ground );
        let distance = select( to_ball( start, direction, top ), to_ground, to_ground > 0.0 );
        let step = distance / f32( steps );
        var left = vec3f( 1.0 );
        for ( var i = 0u; i < steps; i++ )
        {
            let there = start + direction * step * ( f32( i ) + 0.5 );
            let medium = medium_at( length( there ) - ground );
            let through = exp( -medium.extinction * step );
            let scattered = medium.small + medium.dust;
            let gathered = left * ( scattered - scattered * through ) / max( medium.extinction, vec3f( 1e-7 ) );
            second += gathered * light_through( there, to_sun ) / ( 4.0 * pi );
            onwards += gathered;
            left *= through;
        }
        if ( to_ground > 0.0 )
        {
            let there = start + direction * to_ground;
            second += left * light_through( there, to_sun ) * max( dot( normalize( there ), to_sun ), 0.0 ) *
                      ground_albedo / pi;
        }
    }
    let rays = f32( across * across );
    return vec4f( ( second / rays ) / ( 1.0 - min( onwards / rays, vec3f( 0.99 ) ) ), 1.0 );
}

// The upper half of the sky: from the sun's side to the other across, from
// the horizon - where it changes the most, with the most texels - up.
@fragment
fn fs_view( in: Varyings ) -> @location( 0 ) vec4f
{
    // Its first and last texels are the very ends.
    let at = floor( in.position.xy ) / vec2f( 127.0, 95.0 );
    let turn = at.x * pi;
    let up = at.y * at.y;
    let side = sqrt( 1.0 - up * up );
    let direction = vec3f( side * cos( turn ), up, side * sin( turn ) );
    let to_sun = vec3f( sqrt( max( 1.0 - air.sun_up * air.sun_up, 0.0 ) ), air.sun_up, 0.0 );
    let start = vec3f( 0.0, ground + eye, 0.0 );
    let distance = to_ball( start, direction, top );

    let c = dot( direction, to_sun );
    let small_phase = 3.0 / ( 16.0 * pi ) * ( 1.0 + c * c );
    // Cornette and Shanks's.
    const g = 0.8;
    let dust_phase = 3.0 / ( 8.0 * pi ) * ( 1.0 - g * g ) * ( 1.0 + c * c ) /
                     ( ( 2.0 + g * g ) * pow( 1.0 + g * g - 2.0 * g * c, 1.5 ) );
    // Closer together near the eye, where the air is the thickest.
    const steps = 40u;
    var light = vec3f( 0.0 );
    var left = vec3f( 1.0 );
    var before = 0.0;
    for ( var i = 0u; i < steps; i++ )
    {
        let share = f32( i + 1u ) / f32( steps );
        let after = distance * share * share;
        let there = start + direction * ( before + after ) * 0.5;
        let height = length( there ) - ground;
        let medium = medium_at( height );
        let sun = light_through( there, to_sun );
        let again =
            textureSampleLevel( again_map, air_sampler, map_uv( dot( normalize( there ), to_sun ), height ), 0.0 ).rgb;
        let scattered = medium.small * ( small_phase * sun + again ) + medium.dust * ( dust_phase * sun + again );
        let through = exp( -medium.extinction * ( after - before ) );
        light += left * ( scattered - scattered * through ) / max( medium.extinction, vec3f( 1e-7 ) );
        left *= through;
        before = after;
    }
    return vec4f( light, 1.0 );
}
