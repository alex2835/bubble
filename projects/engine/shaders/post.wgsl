// What a drawn picture goes through on its way to the screen: each pixel
// made of its samples, the glow around what is bright, then exposure, contrast and saturation, and linear
// light of any brightness into what a screen shows - ACES as Narkowicz fits
// it. The target's view is sRGB and encodes the result.
//
// The glow (bloom) is what is brighter than a threshold, made half the size
// again and again, then each size over the one before it - Jimenez, Next
// Generation Post Processing in Call of Duty.

struct Post
{
    // A factor.
    exposure: f32,
    bloom: f32,
    threshold: f32,
    contrast: f32,
    saturation: f32,
    vignette: f32,
}

@group( 0 ) @binding( 0 ) var source: texture_2d<f32>;
@group( 0 ) @binding( 1 ) var smooth_sampler: sampler;
@group( 0 ) @binding( 2 ) var<uniform> post: Post;
@group( 0 ) @binding( 3 ) var glow: texture_2d<f32>;
@group( 0 ) @binding( 4 ) var samples: texture_multisampled_2d<f32>;

struct Varyings
{
    @builtin( position ) position: vec4f,
    // From the picture's top left.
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

fn brightness( color: vec3f ) -> f32
{
    return dot( color, vec3f( 0.2126, 0.7152, 0.0722 ) );
}

// A pixel of its samples. A bright one weighs less, as the screen will show
// it: in linear light a lamp's one sample of four would be white already,
// and its edge as jagged as before.
@fragment
fn fs_resolve( in: Varyings ) -> @location( 0 ) vec4f
{
    var total = vec3f( 0.0 );
    var weight = 0.0;
    let count = i32( textureNumSamples( samples ) );
    for ( var i = 0; i < count; i++ )
    {
        let color = textureLoad( samples, vec2i( in.position.xy ), i ).rgb;
        let share = 1.0 / ( 1.0 + max( color.r, max( color.g, color.b ) ) * post.exposure );
        total += color * share;
        weight += share;
    }
    return vec4f( total / weight, 1.0 );
}

fn texel_at( uv: vec2f, texels: vec2f ) -> vec3f
{
    let step = 1.0 / vec2f( textureDimensions( source ) );
    return textureSampleLevel( source, smooth_sampler, uv + texels * step, 0.0 ).rgb;
}

// What of a color glows: over the threshold, coming in smoothly around it.
fn glowing( color: vec3f ) -> vec3f
{
    // As exposed; one absurdly bright texel does not flood the picture.
    let exposed = min( color * post.exposure, vec3f( 1000.0 ) );
    let peak = max( exposed.r, max( exposed.g, exposed.b ) );
    let knee = max( post.threshold * 0.5, 1e-4 );
    let near = clamp( peak - post.threshold + knee, 0.0, 2.0 * knee );
    let over = max( near * near / ( 4.0 * knee ), peak - post.threshold );
    return exposed * max( over, 0.0 ) / max( peak, 1e-4 );
}

// The first of the smaller pictures: what glows. Dark weighs more than
// bright, so a lone bright pixel does not blink as the camera moves.
@fragment
fn fs_glow( in: Varyings ) -> @location( 0 ) vec4f
{
    var total = vec3f( 0.0 );
    var weight = 0.0;
    for ( var y = -1; y <= 1; y++ )
    {
        for ( var x = -1; x <= 1; x++ )
        {
            // Between texels: each is four of them.
            let color = glowing( texel_at( in.uv, vec2f( f32( x ), f32( y ) ) * 2.0 ) );
            let share = ( 2.0 - f32( abs( x ) ) ) * ( 2.0 - f32( abs( y ) ) ) / ( 1.0 + brightness( color ) );
            total += color * share;
            weight += share;
        }
    }
    return vec4f( total / weight, 1.0 );
}

// Half the size: 13 lookups weighted so nothing jumps from texel to texel.
@fragment
fn fs_smaller( in: Varyings ) -> @location( 0 ) vec4f
{
    var total = texel_at( in.uv, vec2f( 0.0 ) ) * 0.125;
    for ( var i = 0u; i < 4u; i++ )
    {
        let corner = vec2f( f32( i & 1u ), f32( i >> 1u ) ) * 2.0 - 1.0;
        let side = select( vec2f( corner.x, 0.0 ), vec2f( 0.0, corner.x ), i >= 2u );
        total += texel_at( in.uv, corner ) * 0.125;
        total += texel_at( in.uv, corner * 2.0 ) * 0.03125;
        total += texel_at( in.uv, side * 2.0 ) * 0.0625;
    }
    return vec4f( total, 1.0 );
}

// A smaller picture over the one twice its size, smoothed; its alpha is how
// much of it there is, the wider glow over the narrower.
@fragment
fn fs_larger( in: Varyings ) -> @location( 0 ) vec4f
{
    var total = vec3f( 0.0 );
    for ( var y = -1; y <= 1; y++ )
    {
        for ( var x = -1; x <= 1; x++ )
        {
            let share = ( 2.0 - f32( abs( x ) ) ) * ( 2.0 - f32( abs( y ) ) ) / 16.0;
            total += texel_at( in.uv, vec2f( f32( x ), f32( y ) ) ) * share;
        }
    }
    return vec4f( total, 0.6 );
}

fn aces( x: vec3f ) -> vec3f
{
    return saturate( ( x * ( 2.51 * x + 0.03 ) ) / ( x * ( 2.43 * x + 0.59 ) + 0.14 ) );
}

@fragment
fn fs_tonemap( in: Varyings ) -> @location( 0 ) vec4f
{
    // Looked up between its texels: drawn at another size than the target's
    // (RenderView::SetScale), it is stretched over it.
    var color = textureSampleLevel( source, smooth_sampler, in.uv, 0.0 ).rgb * post.exposure;
    if ( post.bloom > 0.0 )
    {
        color += textureSampleLevel( glow, smooth_sampler, in.uv, 0.0 ).rgb * post.bloom;
    }
    // 0 in the middle, 1 in the corners.
    let away = length( in.uv * 2.0 - 1.0 ) / sqrt( 2.0 );
    color *= 1.0 - post.vignette * smoothstep( 0.3, 1.0, away );
    if ( post.contrast != 1.0 )
    {
        // About middle grey, which stays.
        color = pow( max( color, vec3f( 1e-6 ) ) / 0.18, vec3f( post.contrast ) ) * 0.18;
    }
    color = max( mix( vec3f( brightness( color ) ), color, post.saturation ), vec3f( 0.0 ) );
    return vec4f( aces( color ), 1.0 );
}
