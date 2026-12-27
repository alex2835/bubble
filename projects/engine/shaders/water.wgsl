// Still water: a flat surface that ripples in the wind. It is drawn once
// everything opaque is, and looks at that picture: through itself, at the
// bottom - the deeper, the more of it the water's own color -, and along what
// it reflects, where the picture has it; the sky's elsewhere. Built after
// lit.wgsl, fog.wgsl and wind.wgsl.

struct WaterField
{
    to_world: mat4x4f,
    // Of the light that comes back from its depths.
    color: vec3f,
    // Meters of it through which next to nothing is seen.
    clarity: f32,
    half_size: vec2f,
    // How rough its ripples are, and meters from one to the next.
    waves: f32,
    wave_size: f32,
    // Meters from the shore out to which it foams.
    foam: f32,
}

@group( 2 ) @binding( 0 ) var<storage, read> water_fields: array<WaterField>;
// What is behind: its light, and how far it is along the way the camera looks.
@group( 2 ) @binding( 1 ) var water_behind: texture_2d<f32>;
@group( 2 ) @binding( 2 ) var water_sampler: sampler;

// A ring spreading from where the water was touched; one of no strength ends
// them. No storage buffer: a stage has few, and the lights take most.
struct WaterRing
{
    place: vec3f,
    // Seconds.
    age: f32,
    strength: f32,
}
@group( 2 ) @binding( 3 ) var<uniform> water_ring_list: array<WaterRing, 32>;

// lit.wgsl is of a material's; there is none here.
fn surface( in: SurfaceInput ) -> SurfaceOutput
{
    return surface_defaults( in );
}

struct WaterPoint
{
    @builtin( position ) clip: vec4f,
    @location( 0 ) world: vec3f,
    // From its middle, in meters.
    @location( 1 ) place: vec2f,
    @location( 2 ) @interpolate( flat ) field: u32,
}

@vertex
fn vs_water( @builtin( vertex_index ) index: u32, @builtin( instance_index ) field: u32 ) -> WaterPoint
{
    var corners = array<vec2f, 6>( vec2f( -1.0, -1.0 ), vec2f( -1.0, 1.0 ), vec2f( 1.0, -1.0 ), vec2f( 1.0, -1.0 ),
                                   vec2f( -1.0, 1.0 ), vec2f( 1.0, 1.0 ) );
    let water = water_fields[field];
    var out: WaterPoint;
    let place = corners[index] * water.half_size;
    out.world = ( water.to_world * vec4f( place.x, 0.0, place.y, 1.0 ) ).xyz;
    out.clip = frame.view_projection * vec4f( out.world, 1.0 );
    out.place = place;
    out.field = field;
    return out;
}

// Wind's noise and how it slopes.
fn water_noise( p: vec2f ) -> vec3f
{
    let cell = floor( p );
    let f = p - cell;
    let s = f * f * f * ( f * ( f * 6.0 - 15.0 ) + 10.0 );
    let ds = 30.0 * f * f * ( f * ( f - 2.0 ) + 1.0 );
    let i = vec2i( cell );
    let a = wind_random( bitcast<u32>( i.x ), bitcast<u32>( i.y ) ).x;
    let b = wind_random( bitcast<u32>( i.x + 1 ), bitcast<u32>( i.y ) ).x;
    let c = wind_random( bitcast<u32>( i.x ), bitcast<u32>( i.y + 1 ) ).x;
    let d = wind_random( bitcast<u32>( i.x + 1 ), bitcast<u32>( i.y + 1 ) ).x;
    let k = a - b - c + d;
    return vec3f( a + ( b - a ) * s.x + ( c - a ) * s.y + k * s.x * s.y,
                  ds * ( vec2f( b - a, c - a ) + k * s.yx ) );
}

struct Ripples
{
    // How the surface slopes along the world's X and Z.
    slope: vec2f,
    // What of its slopes is finer than a pixel, squared: it blurs what the
    // water reflects instead.
    lost: f32,
}

// Ripples of ever smaller sizes, each running its own way, the smaller the
// slower, more or less along the wind. `pixel` is how many meters of the
// water one covers.
fn water_ripples( water: WaterField, place: vec2f, way: vec2f, push: f32, pixel: f32 ) -> Ripples
{
    var out = Ripples( vec2f( 0.0 ), 0.0 );
    let time = frame.time;
    var size = water.wave_size;
    var steep = 0.11 * water.waves * push;
    var turn = mat2x2f( way.x, -way.y, way.y, way.x );
    const step = mat2x2f( 0.7986, -0.6018, 0.6018, 0.7986 );
    for ( var i = 0; i < 6; i++ )
    {
        // Longer across the wind than along it.
        let speed = 0.55 * sqrt( size );
        let along = turn * place;
        let at = vec2f( along.x - time * speed, along.y * 0.55 ) / size + f32( i ) * 17.31;
        let noise = water_noise( at );
        let shown = 1.0 - smoothstep( 0.25, 0.9, pixel / size );
        // The slope of a noise over a cell, whatever the size of that.
        out.slope += ( vec2f( noise.y, noise.z * 0.55 ) * turn ) * steep * shown;
        out.lost += steep * steep * ( 1.0 - shown * shown );
        size *= 0.56;
        steep *= 0.86;
        turn = step * turn;
    }
    return out;
}

// How the rings slope it, along the world's X and Z.
fn water_rings( world: vec3f, pixel: f32 ) -> vec2f
{
    var slope = vec2f( 0.0 );
    for ( var i = 0u; i < 32u; i++ )
    {
        let ring = water_ring_list[i];
        let aside = world.xz - ring.place.xz;
        let away = length( aside );
        let front = 0.1 + 1.1 * ring.age;
        let wide = 0.16 + 0.3 * ring.age;
        if ( ring.strength <= 0.0 )
        {
            // No more of them.
            break;
        }
        // On this water, and here.
        if ( abs( world.y - ring.place.y ) > 1.5 || abs( away - front ) > wide * 2.5 )
        {
            continue;
        }
        let across = ( away - front ) / wide;
        // Longer waves the farther it has gone, gone by the end of its life.
        let long = 0.28 + 0.12 * ring.age;
        let height = ring.strength * exp( -across * across - ring.age * 1.1 ) * saturate( ( 3.5 - ring.age ) * 1.5 ) *
                     ( 1.0 - smoothstep( 0.2, 0.7, pixel / long ) );
        slope += aside / max( away, 0.05 ) * cos( ( away - front ) * 6.2831853 / long ) * height * 0.9;
    }
    return clamp( slope, vec2f( -0.8 ), vec2f( 0.8 ) );
}

// Far along the way the camera looks a point is.
fn water_depth_of( world: vec3f ) -> f32
{
    let m = frame.view_projection;
    return dot( vec4f( m[0].w, m[1].w, m[2].w, m[3].w ), vec4f( world, 1.0 ) );
}

fn water_uv( clip: vec4f ) -> vec2f
{
    return clip.xy / clip.w * vec2f( 0.5, -0.5 ) + 0.5;
}

fn water_seen( uv: vec2f ) -> vec4f
{
    let size = vec2f( textureDimensions( water_behind ) );
    return textureLoad( water_behind, vec2i( clamp( uv * size, vec2f( 0.0 ), size - 1.0 ) ), 0 );
}

// How much the picture is to be believed at a place: less by its edges.
fn water_sure( uv: vec2f ) -> f32
{
    let inside = min( uv, 1.0 - uv );
    return smoothstep( 0.0, 0.22, inside.x ) * smoothstep( 0.0, 0.08, inside.y );
}

// The picture's light at a place. Of what is nearer than `depth`, nothing is
// let in from the pixels next to it.
fn water_seen_at( uv: vec2f, depth: f32 ) -> vec3f
{
    let around = textureGather( 3, water_behind, water_sampler, uv );
    if ( any( around < vec4f( depth * 0.9 - 0.1 ) ) )
    {
        return water_seen( uv ).rgb;
    }
    return textureSampleLevel( water_behind, water_sampler, uv, 0.0 ).rgb;
}

// A ray over the water; its depths are along the way the camera looks.
struct WaterRay
{
    start: vec3f,
    // To its end.
    way: vec3f,
    // Over the ground, away from the eye.
    away: vec3f,
    first_depth: f32,
    last_depth: f32,
}

// Even over the picture is even in 1 / depth.
fn water_ray_depth( ray: WaterRay, at: f32 ) -> f32
{
    return 1.0 / mix( 1.0 / ray.first_depth, 1.0 / ray.last_depth, at );
}

// Whether what the picture has where the ray is, `there` far, stands farther
// off than the ray's start. A mirrored ray goes on away from the eye, over
// the water: what stands before that - a tree on this shore, whoever walks it
// - it never meets.
fn water_ray_ahead( ray: WaterRay, at: f32, there: f32 ) -> bool
{
    let depth = water_ray_depth( ray, at );
    let on_ray = ray.start + ray.way * ( at * depth / ray.last_depth );
    let seen = frame.camera_position + ( on_ray - frame.camera_position ) * ( there / depth );
    return dot( seen - ray.start, ray.away ) > 0.02;
}

// What the picture has along a ray over the water, and in w how much of it
// that is to be believed: nothing past the picture's edge or behind what
// stands in it. What the ray only passes behind hides what it meets: taken for
// it, it would leave a copy of itself on the water at every step. What stands
// before the water is looked past, to its side: the far shore goes on there,
// and anything else put in its place would draw its outline on the water.
// Only what is much farther than it counts there: a thing of its own size
// does not go on.
fn water_mirror( start: vec3f, direction: vec3f ) -> vec4f
{
    const steps = 40;
    // Shares of the picture's width to a side.
    var sides = array<f32, 8>( 0.03, -0.03, 0.08, -0.08, 0.16, -0.16, 0.3, -0.3 );
    let from_depth = water_depth_of( start );
    // No farther than the camera's plane.
    let toward = water_depth_of( start + direction ) - from_depth;
    var reach = 400.0;
    if ( toward < 0.0 )
    {
        reach = min( reach, from_depth * 0.9 / -toward );
    }
    let first = frame.view_projection * vec4f( start, 1.0 );
    let last = frame.view_projection * vec4f( start + direction * reach, 1.0 );
    let first_uv = water_uv( first );
    let last_uv = water_uv( last );
    // Over the picture alone: to where the ray leaves it.
    let run = last_uv - first_uv;
    let to_edge = max( ( select( vec2f( 0.0 ), vec2f( 1.0 ), run > vec2f( 0.0 ) ) - first_uv ) /
                           select( run, vec2f( 1e-6 ), abs( run ) < vec2f( 1e-6 ) ),
                       vec2f( 0.0 ) );
    let whole = min( 1.0, min( to_edge.x, to_edge.y ) );
    let from_eye = vec3f( start.x - frame.camera_position.x, 0.0, start.z - frame.camera_position.z );
    let line = WaterRay( start, direction * reach, from_eye / max( length( from_eye ), 1e-4 ), first.w, last.w );
    var before = 0.0;
    var before_depth = first.w;
    // How far what hides the ray is; 0 while it is in the open.
    var veil = 0.0;
    // Where it was seen last, and what it went behind: how sure that is it.
    var open_at = 0.0;
    var behind_at = 0.0;
    var behind_share = 0.0;
    // How far to a side it looks past what is before the water.
    var aside = 0.0;
    var before_water = false;
    for ( var i = 1; i <= steps; i++ )
    {
        // Closer steps by the water, where things stand in it.
        let part = f32( i ) / f32( steps );
        let at = whole * part * ( 0.35 + 0.65 * part );
        let depth = water_ray_depth( line, at );
        let stride = abs( depth - before_depth );
        let uv = first_uv + run * at;
        var there = water_seen( uv ).w;
        before_water = there < depth && !water_ray_ahead( line, at, there );
        if ( before_water )
        {
            let far = there * 2.5;
            // As a step ago if that still does.
            var past_it = aside != 0.0;
            if ( past_it )
            {
                let beside = water_seen( uv + vec2f( aside, 0.0 ) ).w;
                past_it = beside >= depth || ( beside > far && water_ray_ahead( line, at, beside ) );
                there = select( there, beside, past_it );
            }
            for ( var j = 0; j < 8 && !past_it; j++ )
            {
                let x = uv.x + sides[j];
                if ( x <= 0.0 || x >= 1.0 )
                {
                    continue;
                }
                let beside = water_seen( vec2f( x, uv.y ) ).w;
                if ( beside >= depth || ( beside > far && water_ray_ahead( line, at, beside ) ) )
                {
                    aside = sides[j];
                    there = beside;
                    past_it = true;
                }
            }
            aside = select( 0.0, aside, past_it );
        }
        else
        {
            aside = 0.0;
        }
        let shift = vec2f( aside, 0.0 );
        if ( there >= depth )
        {
            // Out in the open: what it went behind is not what it meets.
            veil = 0.0;
            open_at = at;
            behind_share = 0.0;
        }
        else
        {
            // What hid the ray a step ago may still do so.
            let past = select( 0.0, veil * 1.3 + 0.3, veil > 0.0 );
            if ( there > past && water_ray_ahead( line, at, there ) )
            {
                // Gone behind something; where, by halves.
                var low = before;
                var high = at;
                for ( var j = 0; j < 5; j++ )
                {
                    let middle = ( low + high ) * 0.5;
                    let middle_there = water_seen( first_uv + run * middle + shift ).w;
                    if ( middle_there < water_ray_depth( line, middle ) && middle_there > past &&
                         water_ray_ahead( line, middle, middle_there ) )
                    {
                        high = middle;
                    }
                    else
                    {
                        low = middle;
                    }
                }
                let hit_uv = first_uv + run * high;
                let hit = water_seen( hit_uv + shift ).w;
                let ray = water_ray_depth( line, high );
                // Far behind it, the ray is out of sight, not at it. Where it
                // met this behind something else, what is seen first will do.
                let by = ( ray - hit ) / ( 0.15 + ray * 0.015 + stride * 0.05 );
                if ( veil > 0.0 || by < 1.0 )
                {
                    return vec4f( water_seen_at( hit_uv + shift, hit ), water_sure( hit_uv ) );
                }
                behind_at = high;
                behind_share = 1.0 - smoothstep( 2.0, 10.0, by );
            }
            veil = there;
        }
        before = at;
        before_depth = depth;
    }
    if ( veil == 0.0 )
    {
        return vec4f( 0.0 );
    }
    // Gone behind something and not come out: more likely more of the same,
    // or of what was seen before it, than the open sky. Behind what is before
    // the water the ray may as well have left the picture, as those beside it.
    let open_uv = first_uv + run * open_at;
    let behind_uv = first_uv + run * behind_at;
    let sure = water_sure( select( mix( open_uv, behind_uv, behind_share ), first_uv + run * whole,
                                           before_water ) );
    return vec4f( mix( water_seen_at( open_uv, water_seen( open_uv ).w ),
                       water_seen_at( behind_uv, water_seen( behind_uv ).w ), behind_share ),
                  sure );
}

// Light drawn together by the ripples over it: thin bright lines on the
// bottom.
fn water_caustics( place: vec2f, size: f32 ) -> f32
{
    let t = frame.time * 0.35;
    let p = place / ( size * 0.45 );
    let bent = p + 0.6 * water_noise( p * 0.7 + t ).yz;
    let a = 1.0 - abs( water_noise( bent + vec2f( t, -t * 0.7 ) ).x * 2.0 - 1.0 );
    let b = 1.0 - abs( water_noise( bent * 1.3 - vec2f( t * 0.8, t ) + 31.7 ).x * 2.0 - 1.0 );
    return pow( a * b, 5.0 ) * 6.0;
}

@fragment
fn fs_water( in: WaterPoint ) -> @location( 0 ) vec4f
{
    let water = water_fields[in.field];
    let to_eye = frame.camera_position - in.world;
    let away = length( to_eye );
    let v = to_eye / max( away, 1e-4 );
    let over = normalize( water.to_world[1].xyz );
    let above = dot( over, v ) >= 0.0;
    let up = select( -over, over, above );
    let pixel = length( fwidth( in.world ) );

    var way = vec2f( 0.0, 1.0 );
    var push = 0.55;
    if ( frame.wind.strength > 0.0 )
    {
        // Gusts run over it as they do over grass.
        way = frame.wind.way;
        push = 0.4 + 1.6 * wind_push( frame.wind, gust_at( frame.wind, in.world.xz ) );
    }
    var ripples = water_ripples( water, in.world.xz, way, push, pixel );
    ripples.slope += water_rings( in.world, pixel );
    let n = normalize( up - vec3f( ripples.slope.x, 0.0, ripples.slope.y ) );
    let n_dot_v = max( dot( n, v ), 0.02 );
    let zones = zones_at( in.world, up );
    let sky_share = frame.sky_light * zones.w;
    let around = textureSampleLevel( sky_diffuse, sky_sampler, up, 0.0 ).rgb * sky_share + zones.rgb;

    // The bottom, straight on, and as the ripples bend the way to it.
    let depth = water_depth_of( in.world );
    let here = water_uv( frame.view_projection * vec4f( in.world, 1.0 ) );
    var uv = here;
    var there = water_seen( uv ).w;
    let straight = in.world - v * away * max( there / depth - 1.0, 0.0 );
    let straight_down = max( dot( in.world - straight, up ), 0.0 );
    let aside = in.world - v * min( away * max( there / depth - 1.0, 0.0 ), 60.0 ) -
                vec3f( ripples.slope.x, 0.0, ripples.slope.y ) * min( straight_down, 3.0 ) * 1.4;
    let bent_clip = frame.view_projection * vec4f( aside, 1.0 );
    if ( bent_clip.w > 0.0 )
    {
        let bent_uv = water_uv( bent_clip );
        let bent_there = water_seen( bent_uv ).w;
        // Not what stands out of the water before it.
        if ( bent_there > depth && all( bent_uv > vec2f( 0.0 ) ) && all( bent_uv < vec2f( 1.0 ) ) )
        {
            uv = bent_uv;
            there = bent_there;
        }
    }
    var through = max( there / depth - 1.0, 0.0 ) * away;
    var bottom = in.world - v * through;
    let down = max( dot( in.world - bottom, up ), 0.0 );
    var behind = textureSampleLevel( water_behind, water_sampler, uv, 0.0 ).rgb;
    // Its fog is the water's, further on.
    let its_fog = fog_to( bottom );
    behind = max( behind - its_fog.rgb, vec3f( 0.0 ) ) / max( 1.0 - its_fog.w, 0.1 );
    if ( !above )
    {
        // From under it, what is behind is the open: the water is between
        // it and the eye.
        through = away;
    }

    let tint = water.color / max( max( water.color.r, max( water.color.g, water.color.b ) ), 1e-3 );
    let lost = 3.0 / max( water.clarity, 0.01 ) * ( 1.5 - tint );
    // Down to the bottom the light had to come as well.
    let kept = exp( -lost * ( through + select( 0.0, down, above ) ) * 0.6 );
    let own_share = 1.0 - exp( -through * 2.2 / max( water.clarity, 0.01 ) );

    var glints = vec3f( 0.0 );
    var on_foam = around;
    var in_water = around;
    // What ripples too fine to see do to the sun's reflection.
    let roughness = clamp( sqrt( 0.0016 + sqrt( ripples.lost ) * 0.35 ), 0.05, 0.6 );
    let first_light = lights_from( in.world );
    for ( var word = 0u; word < frame.light_words; word++ )
    {
        for ( var left = light_bits[first_light + word]; left != 0u; left &= left - 1u )
        {
            let i = word * 32u + firstTrailingBit( left );
            let light = lights[i];
            let reaching = light_reaching( light, in.world );
            if ( all( reaching.radiance <= vec3f( 0.0 ) ) )
            {
                continue;
            }
            let l = reaching.direction;
            let n_dot_l = dot( n, l );
            let up_dot_l = dot( up, l );
            if ( up_dot_l <= 0.0 )
            {
                continue;
            }
            let radiance = reaching.radiance * light_through( light, in.world, up );
            on_foam += radiance * up_dot_l / pi;
            in_water += radiance * up_dot_l / pi;
            if ( light.directional == 1u && above && down > 0.02 && down < 8.0 )
            {
                let sun_on = light_through( light, bottom, up );
                let bright = water_caustics( bottom.xz + l.xz * down, water.wave_size ) * saturate( down * 3.0 );
                behind *= 1.0 + bright * sun_on * up_dot_l * saturate( 1.0 - down / 8.0 ) *
                              saturate( 1.0 - away / 60.0 );
            }
            if ( n_dot_l <= 0.0 )
            {
                continue;
            }
            let h = normalize( l + v );
            glints += radiance * n_dot_l * distribution_ggx( saturate( dot( n, h ) ), roughness ) *
                      visibility_smith( n_dot_v, n_dot_l, roughness ) *
                      fresnel_schlick( saturate( dot( v, h ) ), vec3f( 0.02 ) );
        }
    }
    var color = behind * kept + water.color * in_water * own_share;

    // What it mirrors. Rough far water never shows its edge-on whole.
    let fresnel = 0.02 + 0.98 * pow( 1.0 - n_dot_v, 5.0 ) / ( 1.0 + 6.0 * roughness * roughness );
    var bounced = reflect( -v, n );
    bounced = normalize( bounced + up * max( 0.02 - dot( bounced, up ), 0.0 ) * 2.0 );
    let last_level = f32( textureNumLevels( sky_specular ) - 1u );
    let open = textureSampleLevel( sky_specular, sky_sampler, bounced, roughness * 0.7 * last_level ).rgb;
    let fogged = fog_to( in.world );
    color = color * ( 1.0 - fresnel ) + glints;
    var mirrored = ( open * sky_share + zones.rgb ) * ( 1.0 - fogged.w ) + fogged.rgb;
    if ( above )
    {
        let found = water_mirror( in.world, bounced );
        // The picture's fog is on it already.
        mirrored = mix( mirrored, found.rgb, found.w );
    }

    // Foam where it is shallow, in patches that come and go.
    var foamy = 0.0;
    if ( water.foam > 0.0 && above )
    {
        let near_shore = saturate( 1.0 - straight_down / water.foam );
        let lap = 0.12 * sin( frame.time * 0.9 + water_noise( in.world.xz * 0.35 ).x * 9.0 );
        // Torn into flakes, the larger of them drifting.
        let flakes = water_noise( in.world.xz * 2.3 - way * frame.time * 0.12 ).x * 0.45 +
                     water_noise( in.world.xz * 6.1 + way.yx * frame.time * 0.2 ).x * 0.3 +
                     water_noise( in.world.xz * 17.0 ).x * 0.25;
        foamy = smoothstep( 0.62, 0.95, near_shore + lap + ( flakes - 0.5 ) * 1.3 ) * 0.7;
    }
    color = mix( color, on_foam * 0.75, foamy );
    color = color * ( 1.0 - fogged.w ) + fogged.rgb * ( 1.0 - fresnel ) + mirrored * fresnel * ( 1.0 - foamy );

    // Thinning out onto the shore rather than ending at it.
    let edge = saturate( straight_down / 0.06 );
    return vec4f( color, select( edge, 1.0, !above ) );
}

// An eye under it sees all through it: laid over the whole picture.
struct WaterVeil
{
    @builtin( position ) clip: vec4f,
    @location( 0 ) at: vec2f,
    @location( 1 ) @interpolate( flat ) field: u32,
}

@vertex
fn vs_water_veil( @builtin( vertex_index ) index: u32, @builtin( instance_index ) field: u32 ) -> WaterVeil
{
    let at = vec2f( f32( index & 1u ) * 4.0 - 1.0, f32( index >> 1u ) * 4.0 - 1.0 );
    return WaterVeil( vec4f( at, 0.0, 1.0 ), at, field );
}

@fragment
fn fs_water_veil( in: WaterVeil ) -> @location( 0 ) vec4f
{
    let water = water_fields[in.field];
    let m = transpose( frame.view_projection );
    // What the camera sees there lies on two planes.
    var way = normalize( cross( m[0].xyz - in.at.x * m[3].xyz, m[1].xyz - in.at.y * m[3].xyz ) );
    var along = dot( way, m[3].xyz );
    way = select( way, -way, along < 0.0 );
    along = max( abs( along ), 1e-4 );
    var through = water_seen( in.at * vec2f( 0.5, -0.5 ) + 0.5 ).w / along;
    let up = normalize( water.to_world[1].xyz );
    let rise = dot( way, up );
    // From where the picture begins, a bit before the eye: of an eye by the
    // surface a part of it is under and a part is not, and the surface nearer
    // than that is never drawn.
    let begins = dot( m[2], vec4f( frame.camera_position, 1.0 ) ) / max( along - dot( m[2].xyz, way ), 1e-6 );
    let deep = dot( water.to_world[3].xyz - frame.camera_position, up ) - rise * begins;
    if ( deep <= 0.0 )
    {
        discard;
    }
    through = max( through - begins, 0.0 );
    if ( rise > 0.0 )
    {
        // Out through the surface.
        through = min( through, deep / max( rise, 1e-4 ) );
    }
    // The light that got down here.
    var reaching = textureSampleLevel( sky_diffuse, sky_sampler, up, 0.0 ).rgb * frame.sky_light;
    for ( var i = 0u; i < frame.light_count; i++ )
    {
        if ( lights[i].directional == 1u )
        {
            let light = light_reaching( lights[i], frame.camera_position );
            reaching += light.radiance * saturate( dot( up, light.direction ) ) / pi;
        }
    }
    let share = 1.0 - exp( -through * 2.2 / max( water.clarity, 0.01 ) );
    // Brighter toward the surface, darker down.
    let level = exp( -deep * 0.35 / max( water.clarity, 0.01 ) ) * ( 1.0 + 0.45 * rise );
    return vec4f( water.color * reaching * level, share );
}
