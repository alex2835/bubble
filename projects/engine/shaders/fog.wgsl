// Fog: how much of it is between the eye and a point. As thick as its
// density says up to its height, thinner over it. Built in after lit.wgsl
// and sky.wgsl, whose uniforms hold a Fog.

struct Fog
{
    // In linear light.
    color: vec3f,
    // A meter of it hides about this share of what is behind.
    density: f32,
    height: f32,
    // How quickly it thins over its height, a share a meter; 0 does not.
    falloff: f32,
    // Meters from the eye without it.
    start: f32,
    // How much of it the sky is seen through.
    sky: f32,
    to_sun: vec3f,
    // How much of its color is the sky's behind it: 0 its own alone.
    from_sky: f32,
    // The sun's light it sends on, more the nearer one looks to the sun.
    glow: vec3f,
    // How far, in meters, that and the lamps' light are looked up with their
    // shadows (fog_volume.wgsl); 0, the sun's glow has none and lamps' is not.
    volume: f32,
}

// The share of the sun's light fog sends at an angle from the way it came
// (Henyey and Greenstein's).
fn fog_phase( cos_away: f32 ) -> f32
{
    const g = 0.6;
    return ( 1.0 - g * g ) / ( 4.0 * 3.14159265 * pow( 1.0 + g * g - 2.0 * g * cos_away, 1.5 ) );
}

// Where the sky's own color is looked for along a direction: at the horizon,
// for what looks down at the ground.
fn fog_backdrop( direction: vec3f ) -> vec3f
{
    return normalize( vec3f( direction.x, max( direction.y, 0.0 ) + 0.01, direction.z ) );
}

// Its thickness at a height over its own, times its density.
fn fog_at( over: f32, falloff: f32 ) -> f32
{
    return exp( -falloff * max( over, 0.0 ) );
}

// That summed up from its height to there.
fn fog_up_to( over: f32, falloff: f32 ) -> f32
{
    if ( over <= 0.0 || falloff <= 0.0 )
    {
        return over;
    }
    return ( 1.0 - exp( -falloff * over ) ) / falloff;
}

// 0 clear, 1 nothing but fog: from the eye's height along a direction.
fn fog_share( fog: Fog, eye_height: f32, direction: vec3f, distance: f32 ) -> f32
{
    if ( fog.density <= 0.0 || distance <= fog.start )
    {
        return 0.0;
    }
    let from_height = eye_height + direction.y * fog.start - fog.height;
    let to_height = eye_height + direction.y * distance - fog.height;
    let rise = to_height - from_height;
    var thickness = fog_at( ( from_height + to_height ) * 0.5, fog.falloff );
    if ( abs( rise ) > 0.01 )
    {
        thickness = ( fog_up_to( to_height, fog.falloff ) - fog_up_to( from_height, fog.falloff ) ) / rise;
    }
    return 1.0 - exp( -fog.density * thickness * ( distance - fog.start ) );
}

// What of what is seen a stretch of it has: from one distance to another.
fn fog_between( fog: Fog, eye_height: f32, direction: vec3f, stretch: vec2f ) -> f32
{
    return fog_share( fog, eye_height, direction, stretch.y ) - fog_share( fog, eye_height, direction, stretch.x );
}

// The light in it from the eye to a distance, of what fog_volume.wgsl worked
// out: `uv` is where in the picture that is, from the top left.
fn fog_air( air: texture_3d<f32>, air_sampler: sampler, fog: Fog, uv: vec2f, distance: f32 ) -> vec3f
{
    if ( fog.volume <= 0.0 || fog.density <= 0.0 )
    {
        return vec3f( 0.0 );
    }
    // A cell holds what there is up to its far side.
    let cells = vec3f( textureDimensions( air ) );
    let deep = sqrt( saturate( distance / fog.volume ) );
    // Between cells all around: a shaft's edge goes over two of them rather
    // than in steps of one.
    let aside = 0.75 / cells.xy;
    let at = vec3f( uv, deep - 0.5 / cells.z );
    let light = textureSampleLevel( air, air_sampler, at + vec3f( aside.x, aside.y * 0.33, 0.0 ), 0.0 ).rgb +
                textureSampleLevel( air, air_sampler, at + vec3f( -aside.x * 0.33, aside.y, 0.0 ), 0.0 ).rgb +
                textureSampleLevel( air, air_sampler, at - vec3f( aside.x, aside.y * 0.33, 0.0 ), 0.0 ).rgb +
                textureSampleLevel( air, air_sampler, at - vec3f( -aside.x * 0.33, aside.y, 0.0 ), 0.0 ).rgb;
    return light * 0.25 * saturate( deep * cells.z );
}

// What it adds to what is seen through it, and in w the share it hides.
// `behind` is the sky's color there (fog_backdrop), `air` is fog_air's.
fn fog_before( fog: Fog, eye_height: f32, direction: vec3f, distance: f32, behind: vec3f, air: vec3f ) -> vec4f
{
    let hidden = fog_share( fog, eye_height, direction, distance );
    // The sun's glow with no shadows: all of it, or what is past the volume.
    var glowing = hidden;
    if ( fog.volume > 0.0 )
    {
        glowing -= fog_share( fog, eye_height, direction, min( distance, fog.volume ) );
    }
    let glow = fog.glow * fog_phase( dot( direction, fog.to_sun ) ) * max( glowing, 0.0 );
    return vec4f( mix( fog.color, behind, fog.from_sky ) * hidden + glow + air, hidden );
}
