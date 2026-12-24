// The ground grass stands on, drawn from right above: its height alone, as
// the depth (grass.wgsl's ground_at).

@group( 0 ) @binding( 0 ) var<uniform> from_above: mat4x4f;

@vertex
fn vs_main( @location( 0 ) position: vec3f ) -> @builtin( position ) vec4f
{
    return from_above * vec4f( position, 1.0 );
}
