// A line around what a view has outlined: over the finished picture, where
// the mask of it - drawn before, whatever stands in front - ends.

struct Outline
{
    // In linear light.
    color: vec4f,
    // Its width in pixels.
    width: f32,
}

@group( 0 ) @binding( 0 ) var mask: texture_2d<f32>;
@group( 0 ) @binding( 1 ) var<uniform> outline: Outline;

// One triangle over the whole target.
@vertex
fn vs_main( @builtin( vertex_index ) index: u32 ) -> @builtin( position ) vec4f
{
    let corner = vec2f( f32( ( index << 1u ) & 2u ), f32( index & 2u ) );
    return vec4f( corner * 2.0 - 1.0, 0.0, 1.0 );
}

// Outside the target there is nothing.
fn covered( pixel: vec2i ) -> f32
{
    let size = vec2i( textureDimensions( mask ) );
    if ( any( pixel < vec2i( 0 ) ) || any( pixel >= size ) )
    {
        return 0.0;
    }
    return textureLoad( mask, pixel, 0 ).r;
}

@fragment
fn fs_main( @builtin( position ) position: vec4f ) -> @location( 0 ) vec4f
{
    let pixel = vec2i( position.xy );
    let own = covered( pixel );
    let reach = i32( ceil( outline.width ) );
    var near = 0.0;
    for ( var y = -reach; y <= reach; y++ )
    {
        for ( var x = -reach; x <= reach; x++ )
        {
            // Fading over the last pixel, so the line is smooth.
            let within = saturate( outline.width + 0.5 - length( vec2f( f32( x ), f32( y ) ) ) );
            if ( within > 0.0 )
            {
                near = max( near, covered( pixel + vec2i( x, y ) ) * within );
            }
        }
    }
    return vec4f( outline.color.rgb, outline.color.a * near * ( 1.0 - own ) );
}
