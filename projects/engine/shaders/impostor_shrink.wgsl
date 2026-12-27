// An impostor's picture made smaller (gpu_impostors): each texel is the mean of
// a square of the one before, nothing where nothing was drawn, so what comes
// out is by how much of a texel is covered.

struct Shrink
{
    // Where the picture begins in what is drawn into.
    corner: vec2u,
    // The square's side.
    by: u32,
}

@group( 0 ) @binding( 0 ) var<uniform> shrink: Shrink;
@group( 0 ) @binding( 1 ) var larger: texture_2d<f32>;

@vertex
fn vs_main( @builtin( vertex_index ) index: u32 ) -> @builtin( position ) vec4f
{
    // One triangle over all of it.
    return vec4f( f32( index & 1u ) * 4.0 - 1.0, f32( index >> 1u ) * 4.0 - 1.0, 0.0, 1.0 );
}

@fragment
fn fs_main( @builtin( position ) pixel: vec4f ) -> @location( 0 ) vec4f
{
    let first = ( vec2u( pixel.xy ) - shrink.corner ) * shrink.by;
    var sum = vec4f( 0.0 );
    for ( var y = 0u; y < shrink.by; y++ )
    {
        for ( var x = 0u; x < shrink.by; x++ )
        {
            sum += textureLoad( larger, first + vec2u( x, y ), 0 );
        }
    }
    return sum / f32( shrink.by * shrink.by );
}
