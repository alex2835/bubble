// Grass: blades that are nowhere but here. A draw says how many there are,
// and the vertex stage works each out of its number - where it stands, how
// tall it is, which way it leans and how the wind lays it -, standing on the
// ground as it was drawn from above (grass_ground.wgsl). Built after lit.wgsl
// and fog.wgsl, whose frame, lights and sky it is lit with; group 2 is its
// own in place of a material's.

struct Field
{
    // The ground's box in the world: its corner, and across it.
    low: vec3f,
    // A tile's side in meters: blades are numbered within one.
    tile: f32,
    size: vec3f,
    // How many blades a tile has near the eye.
    blades: f32,
    // In linear light, at the tips and at the ground.
    color: vec3f,
    height: f32,
    root_color: vec3f,
    width: f32,
    // The way the wind blows in the world's X and Z, and how far it has come.
    wind_way: vec2f,
    wind_travel: vec2f,
    wind_strength: f32,
    // How much of it is gusts, and how far one is from the next, in meters.
    gusts: f32,
    gust_size: f32,
    // Seconds, for the trembling.
    time: f32,
    // Full to `near` meters, none from `far` on.
    near: f32,
    far: f32,
    // How unlike each other blades are.
    variation: f32,
    // The up of the steepest ground it grows on.
    least_up: f32,
    // How wide a pixel is a meter from the eye.
    pixel: f32,
}

// Blades of one tile drawn as one instance: `first` is the first one's number.
struct Chunk
{
    corner: vec2f,
    seed: u32,
    first: u32,
}

@group( 2 ) @binding( 0 ) var<uniform> field: Field;
@group( 2 ) @binding( 1 ) var<storage, read> chunks: array<Chunk>;
@group( 2 ) @binding( 2 ) var ground: texture_depth_2d;

// lit.wgsl is of a material's; there is none here.
fn surface( in: SurfaceInput ) -> SurfaceOutput
{
    return surface_defaults( in );
}

// Four numbers from 0 to 1 that look like nothing of the two they come of
// (Jarzynski and Olano's pcg).
fn random( a: u32, b: u32 ) -> vec4f
{
    var v = vec4u( a, b, a ^ 0x9e3779b9u, b + 0x7f4a7c15u ) * 1664525u + 1013904223u;
    v += v.yzxy * v.wxyz;
    v ^= v >> vec4u( 16u );
    v += v.yzxy * v.wxyz;
    return vec4f( v >> vec4u( 8u ) ) / 16777216.0;
}

fn noise( p: vec2f ) -> f32
{
    let cell = floor( p );
    let f = p - cell;
    let s = f * f * ( 3.0 - 2.0 * f );
    let i = vec2i( cell );
    let a = random( bitcast<u32>( i.x ), bitcast<u32>( i.y ) ).x;
    let b = random( bitcast<u32>( i.x + 1 ), bitcast<u32>( i.y ) ).x;
    let c = random( bitcast<u32>( i.x ), bitcast<u32>( i.y + 1 ) ).x;
    let d = random( bitcast<u32>( i.x + 1 ), bitcast<u32>( i.y + 1 ) ).x;
    return mix( mix( a, b, s.x ), mix( c, d, s.x ), s.y );
}

// The ground at a place: its normal, and its height in w - far below when
// there is none, or it is too steep.
fn ground_at( place: vec2f ) -> vec4f
{
    const none = vec4f( 0.0, 1.0, 0.0, -1e9 );
    let texels = vec2f( textureDimensions( ground ) );
    let at = ( place - field.low.xz ) / field.size.xz * texels - 0.5;
    let first = floor( at );
    if ( any( first < vec2f( 0.0 ) ) || any( first > texels - 2.0 ) )
    {
        return none;
    }
    let i = vec2i( first );
    let h00 = textureLoad( ground, i, 0 );
    let h10 = textureLoad( ground, i + vec2i( 1, 0 ), 0 );
    let h01 = textureLoad( ground, i + vec2i( 0, 1 ), 0 );
    let h11 = textureLoad( ground, i + vec2i( 1, 1 ), 0 );
    if ( min( min( h00, h10 ), min( h01, h11 ) ) < 0.005 )
    {
        return none;
    }
    let f = at - first;
    // As grass_ground.wgsl's matrix has them: 0.01 the lowest, 0.99 the
    // highest.
    let meters = field.size.y / 0.98;
    let slope = vec2f( mix( h10 - h00, h11 - h01, f.y ), mix( h01 - h00, h11 - h10, f.x ) ) * meters * texels /
                field.size.xz;
    let normal = normalize( vec3f( -slope.x, 1.0, -slope.y ) );
    if ( normal.y < field.least_up )
    {
        return none;
    }
    let height = ( mix( mix( h00, h10, f.x ), mix( h01, h11, f.x ), f.y ) - 0.01 ) * meters;
    return vec4f( normal, field.low.y + height );
}

// How much of a gust is over a place, 0 to 1: fronts across the wind, not
// quite straight, in trains that come and go, all moving along it.
fn gust_at( place: vec2f ) -> f32
{
    let from_wind = place - field.wind_travel;
    let along = dot( from_wind, field.wind_way );
    let across = dot( from_wind, vec2f( -field.wind_way.y, field.wind_way.x ) );
    let size = field.gust_size;
    let bent = noise( vec2f( along, across * 0.6 ) / ( size * 1.7 ) ) * 1.6;
    let wave = 0.5 + 0.5 * sin( 6.2831853 * ( along / size + bent ) );
    // It comes at once and goes slowly.
    let front = wave * wave * ( 0.6 + 0.4 * wave );
    let train = smoothstep( 0.2, 0.7, noise( vec2f( along * 0.45, across * 0.8 ) / ( size * 2.0 ) + 37.0 ) );
    return front * train;
}

struct Blade
{
    @builtin( position ) clip: vec4f,
    @location( 0 ) world: vec3f,
    @location( 1 ) normal: vec3f,
    // The ground's; in w how far up the blade, 0 to 1.
    @location( 2 ) up: vec4f,
    // Its own shade, and how much of a gust is on it.
    @location( 3 ) shade: vec2f,
}

// How much of the grass there is at a distance.
fn kept_at( distance: f32 ) -> f32
{
    return thinned_at( distance ) * ending_at( distance );
}

// Fewer with distance, and wider for it: as much of the ground is hidden.
fn thinned_at( distance: f32 ) -> f32
{
    return pow( min( field.near / max( distance, 1e-3 ), 1.0 ), 1.5 );
}

// Toward where it is seen no more it goes, and nothing makes up for it.
fn ending_at( distance: f32 ) -> f32
{
    return 1.0 - smoothstep( 0.6, 1.0, distance / field.far );
}

// An index holds a blade of the chunk, a row of its four up from the ground
// and a side.
@vertex
fn vs_blade( @builtin( vertex_index ) index: u32, @builtin( instance_index ) at: u32 ) -> Blade
{
    let chunk = chunks[at];
    let number = chunk.first + ( index >> 4u );
    let t = f32( ( index >> 1u ) & 7u ) * 0.25;
    let side_of = f32( index & 1u ) * 2.0 - 1.0;

    // As even as numbers can lie, however many of the first are taken
    // (Roberts's R2), and not quite.
    let tile = random( chunk.seed, 7u );
    let own = random( chunk.seed, number + 16u );
    let more = random( chunk.seed ^ 0x5bd1e995u, number + 16u );
    let even = fract( tile.xy + vec2f( 0.7548776662, 0.5698402909 ) * f32( number ) );
    let place = chunk.corner + fract( even + ( more.xy - 0.5 ) * 0.7 / sqrt( field.blades ) ) * field.tile;

    var out: Blade;
    // A blade that is not there is a point outside the picture.
    out.clip = vec4f( 2.0, 2.0, 2.0, 1.0 );
    let stands = ground_at( place );
    if ( stands.w < -1e8 )
    {
        return out;
    }
    let root = vec3f( place.x, stands.w, place.y );
    let away = distance( root, frame.camera_position );
    // Farther on the last ones go: each shrinks into the ground rather than
    // blinks out, and those left are wider.
    let kept = kept_at( away );
    let rank = number_share( number );
    let grown = saturate( ( kept * 1.25 - rank ) / max( kept * 0.25, 1e-4 ) );
    if ( grown <= 0.0 )
    {
        return out;
    }

    // Taller and lower in patches, and each by itself.
    let patch_of = noise( place / 2.7 );
    let unlike = mix( 1.0, ( 0.45 + 0.85 * patch_of ) * ( 0.7 + 0.6 * own.x ), field.variation );
    let height = field.height * unlike * grown * mix( 0.35, 1.0, ending_at( away ) );

    // How it bends, as an angle at its tip about the way it goes: its own
    // lean, the wind's, and trembling in it.
    let gust = gust_at( place );
    let turn = own.y * 6.2831853;
    let wind = field.wind_strength * ( 1.0 - field.gusts + field.gusts * gust * 2.2 );
    let shaking = field.wind_strength * ( 0.05 + 0.1 * gust ) * sin( field.time * ( 5.0 + 4.0 * own.z ) + own.w * 40.0 );
    var bend = vec2f( cos( turn ), sin( turn ) ) * ( 0.12 + 0.5 * own.z * field.variation ) +
               field.wind_way * ( wind * ( 0.8 + 0.4 * more.z ) + shaking ) +
               vec2f( -field.wind_way.y, field.wind_way.x ) * shaking * 0.7;
    let much = max( length( bend ), 0.01 );
    let way = bend / much;
    // Never quite down.
    let angle = 1.75 * much / ( 1.0 + much );

    // An arc of its length.
    let turned = angle * t;
    let rise = height * sin( turned ) / angle;
    let out_along = height * ( 1.0 - cos( turned ) ) / angle;
    let tangent = vec3f( way.x * sin( turned ), cos( turned ), way.y * sin( turned ) );

    // Flat across the way it bends, more or less, and never edge-on: a blade
    // seen so would be there one frame and gone the next.
    let loose = ( more.w - 0.5 ) * 2.4;
    var side = normalize( vec3f( -way.y, 0.0, way.x ) + vec3f( way.x, 0.0, way.y ) * loose );
    let to_eye = frame.camera_position - root;
    let seen_across = normalize( vec3f( to_eye.z, 0.0, -to_eye.x ) + vec3f( 1e-5, 0.0, 0.0 ) );
    side = normalize( side + seen_across * select( -0.6, 0.6, dot( side, seen_across ) >= 0.0 ) );
    let full = field.width * ( 0.7 + 0.6 * more.x ) * pow( thinned_at( away ), -0.55 );
    let width = max( full, field.pixel * away * 0.8 ) * ( 1.0 - t * t ) * min( grown * 2.0, 1.0 );

    let world = root + vec3f( way.x * out_along, rise - 0.02, way.y * out_along ) + side * side_of * width * 0.5;
    out.clip = frame.view_projection * vec4f( world, 1.0 );
    out.world = world;
    // Round, as a blade folded along its middle is.
    out.normal = normalize( cross( side, tangent ) ) + side * side_of * 0.5;
    out.up = vec4f( stands.xyz, t );
    out.shade = vec2f( mix( 1.0, ( 0.75 + 0.5 * own.w ) * ( 0.8 + 0.4 * noise( place / 11.0 + 91.0 ) ), field.variation ),
                       gust * field.gusts * min( field.wind_strength * 1.6, 1.0 ) );
    return out;
}

// Where a blade is among its tile's: the last are the first to go.
fn number_share( number: u32 ) -> f32
{
    return ( f32( number ) + 0.5 ) / field.blades;
}

@fragment
fn fs_blade( in: Blade ) -> @location( 0 ) vec4f
{
    let t = in.up.w;
    let v = normalize( frame.camera_position - in.world );
    var blade = normalize( in.normal );
    if ( dot( blade, v ) < 0.0 )
    {
        blade = -blade;
    }
    let up = normalize( in.up.xyz );
    // A field is lit much as the ground under it: blades alone would
    // sparkle.
    let away = distance( in.world, frame.camera_position );
    let n = normalize( mix( blade, up, 0.55 + 0.35 * saturate( away / 40.0 ) ) );

    // Laid by a gust it shows its paler side.
    let far_off = saturate( ( away - 30.0 ) / 90.0 );
    let up_it = mix( smoothstep( 0.0, 0.9, t ), 0.7, far_off );
    let albedo = mix( field.root_color, field.color, up_it ) * in.shade.x *
                 ( 1.0 + vec3f( 1.0, 0.85, 0.8 ) * in.shade.y * t );
    // Less light gets down between the blades.
    let open = mix( mix( 0.22, 1.0, t * ( 2.0 - t ) ), 0.85, far_off );

    let zones = zones_at( in.world, up );
    let around = textureSampleLevel( sky_diffuse, sky_sampler, n, 0.0 ).rgb * frame.sky_light * zones.w + zones.rgb;
    var color = around * albedo * open;
    let n_dot_v = max( dot( n, v ), 1e-3 );
    for ( var i = 0u; i < frame.light_count; i++ )
    {
        let light = lights[i];
        let reaching = light_reaching( light, in.world );
        if ( all( reaching.radiance <= vec3f( 0.0 ) ) )
        {
            continue;
        }
        let l = reaching.direction;
        let n_dot_l = dot( n, l );
        let facing = saturate( ( n_dot_l + 0.25 ) / 1.25 );
        // What comes through a blade to who looks at the light, yellower.
        let through = pow( saturate( dot( -v, l ) ), 4.0 ) * 0.9 * t;
        let h = normalize( l + v );
        const roughness = 0.5;
        let shine = distribution_ggx( saturate( dot( n, h ) ), roughness ) *
                    visibility_smith( n_dot_v, max( n_dot_l, 0.0 ), roughness ) *
                    fresnel_schlick( saturate( dot( v, h ) ), vec3f( 0.04 ) ).x * max( n_dot_l, 0.0 ) * t *
                    ( 0.25 + 0.5 * in.shade.y ) * ( 1.0 - far_off );
        color += ( albedo * ( facing + through * vec3f( 1.25, 1.15, 0.45 ) ) / pi * open + vec3f( shine ) ) *
                 reaching.radiance * light_through( light, in.world, up );
    }
    let fogged = fog_to( in.world );
    return vec4f( color * ( 1.0 - fogged.w ) + fogged.rgb, 1.0 );
}
