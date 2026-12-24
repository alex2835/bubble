// Particles: pictures facing the eye, drawn over the surfaces and through
// the same fog. Built after lit.wgsl, whose frame, lights and sky they are
// lit with; group 2 is theirs in place of a material's.

struct Particle
{
    // In the world.
    position: vec3f,
    size: f32,
    // In linear light.
    color: vec4f,
    // Drawn out along this, in the world.
    stretch: vec3f,
    // About the way to the eye.
    turn: f32,
    // Its picture in the texture: the top left, the bottom right.
    uv: vec4f,
    // 1 adds its light, 0 hides what is behind.
    glow: f32,
    // 1 is lit by the world's lights.
    lit: f32,
    // 1 is a soft round spot, with no picture of its own.
    spot: f32,
}

@group( 2 ) @binding( 0 ) var<storage, read> particles: array<Particle>;
@group( 2 ) @binding( 1 ) var picture: texture_2d<f32>;
@group( 2 ) @binding( 2 ) var picture_sampler: sampler;

// lit.wgsl is of a material's; there is none here.
fn surface( in: SurfaceInput ) -> SurfaceOutput
{
    return surface_defaults( in );
}

struct ParticleVaryings
{
    @builtin( position ) clip: vec4f,
    @location( 0 ) world: vec3f,
    @location( 1 ) uv: vec2f,
    // -1 to 1 across it.
    @location( 2 ) across: vec2f,
    @location( 3 ) @interpolate( flat ) color: vec4f,
    @location( 4 ) @interpolate( flat ) kind: vec3f,
}

@vertex
fn vs_particle( @builtin( vertex_index ) index: u32, @builtin( instance_index ) at: u32 ) -> ParticleVaryings
{
    let particle = particles[at];
    // Two triangles.
    var corners = array<u32, 6>( 0u, 1u, 2u, 2u, 1u, 3u );
    let corner = vec2f( f32( corners[index] & 1u ), f32( corners[index] >> 1u ) ) * 2.0 - 1.0;

    // The screen's own ways, from the rows of the matrix that takes there.
    let m = frame.view_projection;
    var right = normalize( vec3f( m[0].x, m[1].x, m[2].x ) );
    var up = normalize( vec3f( m[0].y, m[1].y, m[2].y ) );
    let drawn_out = length( particle.stretch );
    var half = vec2f( particle.size * 0.5 );
    if ( drawn_out > 1e-4 )
    {
        up = particle.stretch / drawn_out;
        let to_eye = normalize( frame.camera_position - particle.position );
        let across = cross( up, to_eye );
        // Flying at the eye it has no width of its own.
        right = select( right, across / max( length( across ), 1e-4 ), length( across ) > 1e-3 );
        half.y += drawn_out * 0.5;
    }
    else
    {
        let turned = vec2f( cos( particle.turn ), sin( particle.turn ) );
        let straight = right;
        right = right * turned.x + up * turned.y;
        up = up * turned.x - straight * turned.y;
    }
    let world = particle.position + right * corner.x * half.x + up * corner.y * half.y;

    var out: ParticleVaryings;
    out.clip = m * vec4f( world, 1.0 );
    out.world = world;
    out.across = corner;
    out.uv = mix( particle.uv.xy, particle.uv.zw, vec2f( corner.x, -corner.y ) * 0.5 + 0.5 );
    out.color = particle.color;
    out.kind = vec3f( particle.glow, particle.lit, particle.spot );
    return out;
}

// The light at a point of the air, from every side alike: what a puff of
// smoke there has.
fn light_in_air( world: vec3f ) -> vec3f
{
    let zones = zones_at( world, vec3f( 0.0 ) );
    let above = textureSampleLevel( sky_diffuse, sky_sampler, vec3f( 0.0, 1.0, 0.0 ), 0.0 ).rgb;
    let below = textureSampleLevel( sky_diffuse, sky_sampler, vec3f( 0.0, -1.0, 0.0 ), 0.0 ).rgb;
    var light = ( above + below ) * 0.5 * frame.sky_light * zones.w + zones.rgb;
    for ( var i = 0u; i < frame.light_count; i++ )
    {
        let reaching = light_reaching( lights[i], world );
        if ( all( reaching.radiance <= vec3f( 0.0 ) ) )
        {
            continue;
        }
        light += reaching.radiance * light_through( lights[i], world, vec3f( 0.0 ) ) * 0.5 / pi;
    }
    return light;
}

// Its color times its alpha: what it adds, and the alpha is what it hides.
@fragment
fn fs_particle( in: ParticleVaryings ) -> @location( 0 ) vec4f
{
    let texel = textureSample( picture, picture_sampler, in.uv );
    var color = in.color * texel;
    if ( in.kind.z > 0.5 )
    {
        let edge = saturate( 1.0 - length( in.across ) );
        color.a *= edge * edge * ( 3.0 - 2.0 * edge );
    }
    if ( color.a <= 0.002 )
    {
        discard;
    }
    if ( in.kind.y > 0.5 )
    {
        color = vec4f( color.rgb * light_in_air( in.world ), color.a );
    }
    let glow = in.kind.x;
    let away = in.world - frame.camera_position;
    let distance = max( length( away ), 1e-4 );
    let hidden = fog_share( frame.fog, frame.camera_position.y, away / distance, distance );
    // What only adds light fades in the fog, taking none of its color.
    let seen = mix( color.rgb, frame.fog.color * ( 1.0 - glow ), hidden );
    return vec4f( seen * color.a, color.a * ( 1.0 - glow ) );
}
