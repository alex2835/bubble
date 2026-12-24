// Ambient occlusion: how much of the light from all around reaches each
// point of the picture, from its depth alone - GTAO, "Practical Realtime
// Strategies for Accurate Indirect Occlusion" (Jimenez and others, 2016), as
// Intel's XeGTAO lays it out. At half the picture's size: fs_occlusion looks
// about each point, a little otherwise in each of 4×4 neighbours, and
// fs_smooth evens those out. lit.wgsl reads the map.

struct Occlusion
{
    // What a direction on the screen is at a depth of 1: from -1..1 across
    // to the view's meters.
    to_view: vec2f,
    // The projection's: distance = depth.y / ( stored + depth.x ).
    depth: vec2f,
    // How far a thing darkens another, in meters.
    radius: f32,
    // The share is raised to it.
    strength: f32,
    // How many pixels a meter is at a distance of 1.
    pixels: f32,
}

@group( 0 ) @binding( 0 ) var<uniform> settings: Occlusion;
@group( 0 ) @binding( 1 ) var depth_map: texture_depth_2d;
// The share that reaches a point, and 1 / its distance: straight along a
// flat surface on the screen, which the distance is not.
@group( 0 ) @binding( 2 ) var rough_map: texture_2d<f32>;

@vertex
fn vs_main( @builtin( vertex_index ) vertex: u32 ) -> @builtin( position ) vec4f
{
    let corner = vec2f( f32( ( vertex << 1u ) & 2u ), f32( vertex & 2u ) );
    return vec4f( corner * 2.0 - 1.0, 0.0, 1.0 );
}

const pi = 3.14159265;
const slices = 2u;
const steps = 5u;

// Where the surface at a pixel is, from the eye: X right, Y up, -Z ahead.
fn position_at( pixel: vec2i ) -> vec3f
{
    let size = vec2i( textureDimensions( depth_map ) );
    let at = clamp( pixel, vec2i( 0 ), size - 1 );
    let distance = settings.depth.y / ( textureLoad( depth_map, at, 0 ) + settings.depth.x );
    let across = ( vec2f( at ) + 0.5 ) / vec2f( size ) * vec2f( 2.0, -2.0 ) + vec2f( -1.0, 1.0 );
    return vec3f( across * settings.to_view * distance, -distance );
}

// The way along the surface from its neighbours on either side: the one that
// is on the same surface, the nearer in depth.
fn along( here: vec3f, before: vec3f, after: vec3f ) -> vec3f
{
    let back = here - before;
    let on = after - here;
    return select( on, back, abs( back.z ) < abs( on.z ) );
}

// The highest thing that way, as the cosine of its angle from the way to the
// eye; `lowest` with none. What is near the radius counts for less.
fn horizon( here: vec3f, to_eye: vec3f, pixel: vec2i, step: vec2f, lowest: f32, highest: f32 ) -> f32
{
    let there = position_at( pixel + vec2i( round( step ) ) ) - here;
    let far = length( there );
    let share = saturate( ( 1.0 - far / settings.radius ) / 0.6 );
    return max( highest, mix( lowest, dot( there / max( far, 1e-5 ), to_eye ), share ) );
}

@fragment
fn fs_occlusion( @builtin( position ) at: vec4f ) -> @location( 0 ) vec4f
{
    let texel = vec2i( at.xy );
    let pixel = texel * 2;
    let size = vec2i( textureDimensions( depth_map ) );
    // Nothing is there.
    if ( textureLoad( depth_map, min( pixel, size - 1 ), 0 ) <= 0.0 )
    {
        return vec4f( 1.0, 0.0, 0.0, 1.0 );
    }
    let here = position_at( pixel );
    let near = 1.0 / -here.z;
    // A radius over a quarter of the picture would only step over things.
    let reach = min( settings.radius * settings.pixels * near, f32( size.y ) * 0.25 );
    if ( reach < 2.0 )
    {
        return vec4f( 1.0, near, 0.0, 1.0 );
    }
    let right = along( here, position_at( pixel - vec2i( 1, 0 ) ), position_at( pixel + vec2i( 1, 0 ) ) );
    let up = along( here, position_at( pixel + vec2i( 0, 1 ) ), position_at( pixel - vec2i( 0, 1 ) ) );
    let normal = normalize( cross( right, up ) );
    let to_eye = normalize( -here );

    let turn = f32( ( ( ( texel.x + texel.y ) & 3 ) << 2u ) + ( texel.x & 3 ) ) / 16.0;
    let start = f32( ( texel.y - texel.x ) & 3 ) / 4.0 + 0.125;
    var visible = 0.0;
    for ( var slice = 0u; slice < slices; slice++ )
    {
        // A plane through the eye and the point, turned about the line
        // between them: the arc of it that is open, as the surface sees it.
        let angle = ( f32( slice ) + turn ) * pi / f32( slices );
        let way = vec2f( cos( angle ), sin( angle ) );
        let ahead = vec3f( way, 0.0 );
        let level = ahead - dot( ahead, to_eye ) * to_eye;
        let axis = normalize( cross( level, to_eye ) );
        let flat_normal = normal - axis * dot( normal, axis );
        let flat_length = max( length( flat_normal ), 1e-5 );
        let cos_n = saturate( dot( flat_normal, to_eye ) / flat_length );
        let n = select( -1.0, 1.0, dot( level, flat_normal ) >= 0.0 ) * acos( cos_n );

        // The surface itself bounds it when nothing stands over it.
        let lowest = vec2f( cos( n + pi * 0.5 ), cos( n - pi * 0.5 ) );
        var highest = lowest;
        for ( var i = 0u; i < steps; i++ )
        {
            // Closer together near the point, where things touch.
            let share = ( f32( i ) + start ) / f32( steps );
            let step = way * vec2f( 1.0, -1.0 ) * ( share * share * reach + 1.4 );
            highest.x = horizon( here, to_eye, pixel, step, lowest.x, highest.x );
            highest.y = horizon( here, to_eye, pixel, -step, lowest.y, highest.y );
        }
        let ends = vec2f( acos( clamp( highest.x, -1.0, 1.0 ) ), -acos( clamp( highest.y, -1.0, 1.0 ) ) );
        let arcs = ( vec2f( cos_n ) + 2.0 * ends * sin( n ) - cos( 2.0 * ends - n ) ) * 0.25;
        visible += flat_length * ( arcs.x + arcs.y );
    }
    visible = pow( saturate( visible / f32( slices ) ), settings.strength );
    // Gone where it is a pixel or two, rather than cut off.
    visible = mix( 1.0, visible, saturate( ( reach - 2.0 ) / 6.0 ) );
    return vec4f( visible, near, 0.0, 1.0 );
}

fn rough_at( texel: vec2i ) -> vec2f
{
    let last = vec2i( textureDimensions( rough_map ) ) - 1;
    return textureLoad( rough_map, clamp( texel, vec2i( 0 ), last ), 0 ).rg;
}

// How a surface's 1 / distance changes from a texel to the next.
fn slope( here: f32, before: f32, after: f32 ) -> f32
{
    let back = here - before;
    let on = after - here;
    return select( on, back, abs( back ) < abs( on ) );
}

@fragment
fn fs_smooth( @builtin( position ) at: vec4f ) -> @location( 0 ) vec4f
{
    let texel = vec2i( at.xy );
    let here = rough_at( texel );
    if ( here.g <= 0.0 )
    {
        return vec4f( here, 0.0, 1.0 );
    }
    let slopes = vec2f( slope( here.g, rough_at( texel - vec2i( 1, 0 ) ).g, rough_at( texel + vec2i( 1, 0 ) ).g ),
                        slope( here.g, rough_at( texel - vec2i( 0, 1 ) ).g, rough_at( texel + vec2i( 0, 1 ) ).g ) );
    // Every one of the 4×4 the same, whichever the texel: the ends of five
    // are the same one, half each. Those off its surface left out.
    var sum = 0.0;
    var whole = 0.0;
    for ( var y = -2; y <= 2; y++ )
    {
        for ( var x = -2; x <= 2; x++ )
        {
            let there = rough_at( texel + vec2i( x, y ) );
            let expected = here.g + dot( slopes, vec2f( f32( x ), f32( y ) ) );
            let on = saturate( 1.0 - abs( there.g - expected ) / ( here.g * 0.04 ) );
            let share = on * select( 1.0, 0.5, abs( x ) == 2 ) * select( 1.0, 0.5, abs( y ) == 2 );
            sum += there.r * share;
            whole += share;
        }
    }
    return vec4f( sum / max( whole, 1e-4 ), here.g, 0.0, 1.0 );
}
