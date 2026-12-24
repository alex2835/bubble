// The sky: what is behind everything, and what it lights surfaces with. Its
// colors go from the horizon up to the zenith and down into the ground; the
// first directional light shows in it as the sun. Or it is the air the sun
// lights, looked up in what atmosphere.wgsl worked out.
//
// Surfaces are lit from two cube maps drawn from it when it changes: what a
// surface reflects, a level blurrier with roughness (GGX, as the lights'),
// and what reaches a rough one from the whole half of the sky over it.

struct Sky
{
    // Turns a point of the screen into the way it looks; the camera's place
    // is left out, for a camera far from the origin.
    screen_to_direction: mat4x4f,
    // In linear light, as the rest.
    zenith: vec3f,
    // The sun's radius in radians; 0 with no sun to show.
    sun_size: f32,
    horizon: vec3f,
    ground: vec3f,
    to_sun: vec3f,
    sun_radiance: vec3f,
    // The eye's, for the fog (fog.wgsl) it looks through.
    eye_height: f32,
    // The sun's before the air took any of it.
    sun_above: vec3f,
    // 1 when the sky is the air's: its ground is how much light the ground
    // sends back then, and it has the zenith's color with no sun at all.
    of_air: f32,
    fog: Fog,
}

@group( 0 ) @binding( 0 ) var<uniform> sky: Sky;
@group( 0 ) @binding( 1 ) var air_sampler: sampler;
@group( 0 ) @binding( 2 ) var air_view: texture_2d<f32>;
// The light in the fog (fog_volume.wgsl).
@group( 0 ) @binding( 3 ) var fog_volume: texture_3d<f32>;

// Kept in step with gpu_sky.cpp.
const specular_size = 128u;
const specular_levels = 6u;
const diffuse_size = 16u;

const pi = 3.14159265;

struct Varyings
{
    @builtin( position ) position: vec4f,
    @location( 0 ) ndc: vec2f,
    // Which face of which level a cube map's pass draws.
    @location( 1 ) @interpolate( flat ) pass_index: u32,
}

// One triangle over the whole target.
@vertex
fn vs_main( @builtin( vertex_index ) index: u32, @builtin( instance_index ) pass_index: u32 ) -> Varyings
{
    var out: Varyings;
    out.ndc = vec2f( f32( ( index << 1u ) & 2u ), f32( index & 2u ) ) * 2.0 - 1.0;
    out.position = vec4f( out.ndc, 0.0, 1.0 );
    out.pass_index = pass_index;
    return out;
}

// The air, from the sun's side - 0 - to the other - 1 -, from the horizon - 0
// - to overhead - 1.
fn air_at( place: vec2f ) -> vec3f
{
    let size = vec2f( textureDimensions( air_view ) );
    let uv = ( place * ( size - 1.0 ) + 0.5 ) / size;
    return textureSampleLevel( air_view, air_sampler, uv, 0.0 ).rgb * sky.sun_above + sky.zenith;
}

fn air_color( direction: vec3f ) -> vec3f
{
    let up = clamp( direction.y, 0.0, 1.0 );
    let along = direction.xz / max( length( direction.xz ), 1e-4 );
    let sun_along = sky.to_sun.xz / max( length( sky.to_sun.xz ), 1e-4 );
    let above = air_at( vec2f( acos( clamp( dot( along, sun_along ), -1.0, 1.0 ) ) / pi, sqrt( up ) ) );
    if ( direction.y >= 0.0 )
    {
        return above;
    }
    let lit = sky.sun_radiance * max( sky.to_sun.y, 0.0 ) / pi + air_at( vec2f( 0.5, 0.8 ) );
    return mix( above, sky.ground * lit, 1.0 - pow( 1.0 + max( direction.y, -1.0 ), 16.0 ) );
}

fn sky_color( direction: vec3f ) -> vec3f
{
    if ( sky.of_air > 0.0 )
    {
        return air_color( direction );
    }
    let up = direction.y;
    if ( up >= 0.0 )
    {
        return mix( sky.horizon, sky.zenith, 1.0 - pow( 1.0 - min( up, 1.0 ), 4.0 ) );
    }
    return mix( sky.horizon, sky.ground, 1.0 - pow( 1.0 + max( up, -1.0 ), 16.0 ) );
}

// The sun's disc and the glow around it: not in the cube maps - the light
// itself is what glints on a surface.
fn sun_color( direction: vec3f ) -> vec3f
{
    if ( sky.sun_size <= 0.0 )
    {
        return vec3f( 0.0 );
    }
    // As good as the angle where it matters, and exact near 0, where a
    // cosine is not.
    let away = length( direction - sky.to_sun );
    let disc = 1.0 - smoothstep( sky.sun_size * 0.9, sky.sun_size * 1.1, away );
    // The air has a glow of its own.
    let glow = exp( -away / ( sky.sun_size * 5.0 ) ) * 0.12 * ( 1.0 - sky.of_air );
    // The ground hides it as it sets.
    return sky.sun_radiance * ( disc * 8.0 + glow ) * smoothstep( -0.01, 0.01, direction.y );
}

@fragment
fn fs_background( in: Varyings ) -> @location( 0 ) vec4f
{
    let point = sky.screen_to_direction * vec4f( in.ndc, 1.0, 1.0 );
    let direction = normalize( point.xyz / point.w );
    // As far as fog goes: past it, one that thins with height shows the
    // sky overhead, one that does not hides it all.
    let uv = in.ndc * vec2f( 0.5, -0.5 ) + 0.5;
    let air = fog_air( fog_volume, air_sampler, sky.fog, uv, sky.fog.volume );
    let fogged = fog_before( sky.fog, sky.eye_height, direction, 10000.0, sky_color( fog_backdrop( direction ) ), air ) *
                 sky.fog.sky;
    return vec4f( ( sky_color( direction ) + sun_color( direction ) ) * ( 1.0 - fogged.w ) + fogged.rgb, 1.0 );
}

// The way a cube map's face looks at a point of it, -1 to 1 with v down.
fn face_direction( face: u32, uv: vec2f ) -> vec3f
{
    switch ( face )
    {
        case 0u: { return normalize( vec3f( 1.0, -uv.y, -uv.x ) ); }
        case 1u: { return normalize( vec3f( -1.0, -uv.y, uv.x ) ); }
        case 2u: { return normalize( vec3f( uv.x, 1.0, uv.y ) ); }
        case 3u: { return normalize( vec3f( uv.x, -1.0, -uv.y ) ); }
        case 4u: { return normalize( vec3f( uv.x, -uv.y, 1.0 ) ); }
        default: { return normalize( vec3f( -uv.x, -uv.y, -1.0 ) ); }
    }
}

// Hammersley's points: spread evenly over the unit square.
fn spread( index: u32, count: u32 ) -> vec2f
{
    return vec2f( ( f32( index ) + 0.5 ) / f32( count ), f32( reverseBits( index ) ) * 2.3283064365386963e-10 );
}

// A direction about Z turned to be about `normal`.
fn around( normal: vec3f, local: vec3f ) -> vec3f
{
    let up = select( vec3f( 0.0, 1.0, 0.0 ), vec3f( 1.0, 0.0, 0.0 ), abs( normal.y ) > 0.9 );
    let tangent = normalize( cross( up, normal ) );
    return tangent * local.x + cross( normal, tangent ) * local.y + normal * local.z;
}

// What a surface of the level's roughness reflects, seen straight on.
@fragment
fn fs_specular( in: Varyings ) -> @location( 0 ) vec4f
{
    let level = in.pass_index / 6u;
    let size = f32( specular_size >> level );
    let direction = face_direction( in.pass_index % 6u, in.position.xy / size * 2.0 - 1.0 );
    if ( level == 0u )
    {
        return vec4f( sky_color( direction ), 1.0 );
    }
    let roughness = f32( level ) / f32( specular_levels - 1u );
    let a2 = roughness * roughness * roughness * roughness;
    const samples = 128u;
    var total = vec3f( 0.0 );
    var weight = 0.0;
    for ( var i = 0u; i < samples; i++ )
    {
        let point = spread( i, samples );
        let cos_half = sqrt( ( 1.0 - point.y ) / ( 1.0 + ( a2 - 1.0 ) * point.y ) );
        let sin_half = sqrt( max( 1.0 - cos_half * cos_half, 0.0 ) );
        let turn = 2.0 * pi * point.x;
        let half = around( direction, vec3f( sin_half * cos( turn ), sin_half * sin( turn ), cos_half ) );
        let light = reflect( -direction, half );
        let n_dot_l = dot( direction, light );
        if ( n_dot_l > 0.0 )
        {
            total += sky_color( light ) * n_dot_l;
            weight += n_dot_l;
        }
    }
    return vec4f( total / max( weight, 1e-4 ), 1.0 );
}

// The light on a surface facing this way, over pi: times its color, what a
// rough one gives back.
@fragment
fn fs_diffuse( in: Varyings ) -> @location( 0 ) vec4f
{
    let normal = face_direction( in.pass_index % 6u, in.position.xy / f32( diffuse_size ) * 2.0 - 1.0 );
    const samples = 256u;
    var total = vec3f( 0.0 );
    for ( var i = 0u; i < samples; i++ )
    {
        let point = spread( i, samples );
        let turn = 2.0 * pi * point.x;
        let out = sqrt( point.y );
        total += sky_color( around( normal, vec3f( out * cos( turn ), out * sin( turn ), sqrt( 1.0 - point.y ) ) ) );
    }
    return vec4f( total / f32( samples ), 1.0 );
}
