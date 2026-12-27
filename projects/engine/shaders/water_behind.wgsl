// The picture so far, for what looks through and along itself (water.wgsl):
// a pixel of its samples, and in alpha how far that is along the way the
// camera looks. Drawn and Depths are declared before it: textures of one
// sample a pixel or of several.

struct BehindView
{
    // What depth keeps is ( z * depth.x + depth.y ) / -z.
    depth: vec2f,
    samples: i32,
    // 0 when nothing asks for the picture, only for how far it is: soft
    // particles with no water in sight.
    color: i32,
}

@group( 0 ) @binding( 0 ) var<uniform> view: BehindView;
@group( 0 ) @binding( 1 ) var drawn: Drawn;
@group( 0 ) @binding( 2 ) var depths: Depths;

@vertex
fn vs_main( @builtin( vertex_index ) index: u32 ) -> @builtin( position ) vec4f
{
    // One triangle over all of it.
    return vec4f( f32( index & 1u ) * 4.0 - 1.0, f32( index >> 1u ) * 4.0 - 1.0, 0.0, 1.0 );
}

@fragment
fn fs_main( @builtin( position ) position: vec4f ) -> @location( 0 ) vec4f
{
    let at = vec2i( position.xy );
    var color = vec3f( 0.0 );
    var weight = 0.0;
    var stored = 0.0;
    for ( var i = 0; i < view.samples; i++ )
    {
        // The nearest of them.
        stored = max( stored, textureLoad( depths, at, i ) );
        if ( view.color == 0 )
        {
            continue;
        }
        let sample = textureLoad( drawn, at, i ).rgb;
        // A bright one weighs less, as in the picture itself.
        let share = 1.0 / ( 1.0 + max( sample.r, max( sample.g, sample.b ) ) );
        color += sample * share;
        weight += share;
    }
    // The sky is as far as the numbers go.
    return vec4f( color / max( weight, 1e-4 ), min( view.depth.y / max( stored + view.depth.x, 1e-6 ), 60000.0 ) );
}
