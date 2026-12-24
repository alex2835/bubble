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
