// A model far off as a picture of itself: a rectangle turned to who looks, on
// it what the model looks like from the nearest of the sides it was taken
// from (gpu_impostors), lit as the model would be. Built after lit.wgsl, whose
// Object holds other things here: `model` is the rectangle - its halves
// across, up and towards who looks, and its middle -, `normal` the model's own
// turn, `tint` where it stands, `skin` which two pictures and how much of the
// second, and the last byte of `bends` how much of it has come over the model.

@group( 2 ) @binding( 0 ) var impostor_color: texture_2d<f32>;
// Its normal - across the picture, up it and out of it -, and how near it is.
@group( 2 ) @binding( 1 ) var impostor_shape: texture_2d<f32>;
// How much light comes through it. All three are by how much of a texel is
// covered.
@group( 2 ) @binding( 2 ) var impostor_through: texture_2d<f32>;
@group( 2 ) @binding( 3 ) var impostor_sampler: sampler;

// As gpu_impostors.cpp has them.
const impostor_sides = 8.0;
const impostor_heights = array<f32, 3>( 0.0872665, 0.6981317, 1.3089969 );
// Half a texel of the smallest level, in the largest's.
const impostor_edge = 4.0;

// lit.wgsl's is a material's: there is none here.
fn surface( in: SurfaceInput ) -> SurfaceOutput
{
    return surface_defaults( in );
}

struct Billboard
{
    @builtin( position ) @invariant clip: vec4f,
    @location( 0 ) world: vec3f,
    // From the picture's top left.
    @location( 1 ) at: vec2f,
    @location( 2 ) @interpolate( flat ) object: u32,
    // How each of the two pictures was taken: its right, and towards who
    // took it, in the world.
    @location( 3 ) @interpolate( flat ) first_right: vec3f,
    @location( 4 ) @interpolate( flat ) first_toward: vec3f,
    @location( 5 ) @interpolate( flat ) second_right: vec3f,
    @location( 6 ) @interpolate( flat ) second_toward: vec3f,
}

fn picture_right( picture: u32 ) -> vec3f
{
    let around = f32( picture % 8u ) * 6.2831853 / impostor_sides;
    return vec3f( cos( around ), 0.0, -sin( around ) );
}

fn picture_toward( picture: u32 ) -> vec3f
{
    let around = f32( picture % 8u ) * 6.2831853 / impostor_sides;
    var heights = impostor_heights;
    let up = heights[picture / 8u];
    return vec3f( sin( around ) * cos( up ), sin( up ), cos( around ) * cos( up ) );
}

@vertex
fn vs_impostor( vertex: Vertex ) -> Billboard
{
    let object = objects[vertex.object];
    let still = object.model * vec4f( vertex.position, 1.0 );
    let first = object.skin & 0xffu;
    let second = ( object.skin >> 8u ) & 0xffu;
    var out: Billboard;
    out.world = swayed( frame.wind, still.xyz, object.tint.xyz, object.bends );
    out.clip = frame.view_projection * vec4f( out.world, 1.0 );
    out.at = vertex.uv;
    out.object = vertex.object;
    out.first_right = normalize( ( object.normal * vec4f( picture_right( first ), 0.0 ) ).xyz );
    out.first_toward = normalize( ( object.normal * vec4f( picture_toward( first ), 0.0 ) ).xyz );
    out.second_right = normalize( ( object.normal * vec4f( picture_right( second ), 0.0 ) ).xyz );
    out.second_toward = normalize( ( object.normal * vec4f( picture_toward( second ), 0.0 ) ).xyz );
    return out;
}

// Where in the textures a picture has a point: those from the side in a row,
// those from above half as large in a row under it.
fn in_picture( picture: u32, at: vec2f ) -> vec2f
{
    let above = picture >= 8u;
    let size = select( vec2f( 1.0 / 8.0, 2.0 / 3.0 ), vec2f( 1.0 / 16.0, 1.0 / 3.0 ), above );
    let corner = select( vec2f( f32( picture ) * size.x, 0.0 ), vec2f( f32( picture - 8u ) * size.x, 2.0 / 3.0 ), above );
    let edge = impostor_edge / ( vec2f( textureDimensions( impostor_color ) ) * size );
    return corner + clamp( at, edge, 1.0 - edge ) * size;
}

// The two pictures an object is seen as - most often it is one of them -, and
// where in the textures.
struct Pictures
{
    first: vec2f,
    second: vec2f,
    share: f32,
    // The same level for both: they may be on different sides of the texture.
    dx: vec2f,
    dy: vec2f,
}

fn pictures_at( in: Billboard ) -> Pictures
{
    let which = objects[in.object].skin;
    var out: Pictures;
    out.first = in_picture( which & 0xffu, in.at );
    out.second = in_picture( ( which >> 8u ) & 0xffu, in.at );
    out.share = f32( ( which >> 16u ) & 0xffu ) / 255.0;
    out.dx = dpdx( out.first );
    out.dy = dpdy( out.first );
    return out;
}

fn of_picture( kind: texture_2d<f32>, at: vec2f, pictures: Pictures ) -> vec4f
{
    return textureSampleGrad( kind, impostor_sampler, at, pictures.dx, pictures.dy );
}

// Where a point of the picture was, not on the rectangle: branches shade one
// another, in their shadow and in the light from all around.
fn in_relief( in: Billboard, near: f32 ) -> vec3f
{
    return in.world + objects[in.object].model[2].xyz * ( near * 2.0 - 1.0 );
}

@fragment
fn fs_impostor( in: Billboard ) -> @location( 0 ) vec4f
{
    let pictures = pictures_at( in );
    let share = pictures.share;
    var first_color = vec4f( 0.0 );
    var second_color = vec4f( 0.0 );
    if ( share < 1.0 )
    {
        first_color = of_picture( impostor_color, pictures.first, pictures ) * ( 1.0 - share );
    }
    if ( share > 0.0 )
    {
        second_color = of_picture( impostor_color, pictures.second, pictures ) * share;
    }
    let color = first_color + second_color;
    let there = ( color.a - impostor_cut ) / max( fwidth( color.a ), 1e-4 ) + 0.5;
    // At a sharp edge there may be next to nothing there, to divide by.
    if ( there <= 0.0 || color.a < 0.05 || dissolved( in.clip.xy ) >= unpack4x8unorm( objects[in.object].bends ).w )
    {
        discard;
    }
    var first_shape = vec4f( 0.0 );
    var second_shape = vec4f( 0.0 );
    var through = 0.0;
    if ( share < 1.0 )
    {
        first_shape = of_picture( impostor_shape, pictures.first, pictures ) * ( 1.0 - share );
        through += of_picture( impostor_through, pictures.first, pictures ).r * ( 1.0 - share );
    }
    if ( share > 0.0 )
    {
        second_shape = of_picture( impostor_shape, pictures.second, pictures ) * share;
        through += of_picture( impostor_through, pictures.second, pictures ).r * share;
    }
    let world = in_relief( in, ( first_shape.w + second_shape.w ) / max( color.a, 1e-3 ) );
    let near = sky_nearness( world );
    let slopes = vec2f( dpdx( near ), dpdy( near ) );
    // Each picture's normal by its own axes; the mean of many is shorter than
    // one, by how far apart they look.
    let first = first_shape.xyz * 2.0 - first_color.a;
    let second = second_shape.xyz * 2.0 - second_color.a;
    let mean = ( in.first_right * first.x + cross( in.first_toward, in.first_right ) * first.y +
                 in.first_toward * first.z + in.second_right * second.x +
                 cross( in.second_toward, in.second_right ) * second.y + in.second_toward * second.z ) / color.a;
    let together = clamp( length( mean ), 0.01, 1.0 );

    var input: SurfaceInput;
    input.position = world;
    input.normal = mean / together;
    input.uv = in.at;
    input.view = normalize( frame.camera_position - input.position );
    input.time = frame.time;
    var shaded = surface_defaults( input );
    shaded.albedo = color.rgb / color.a;
    shaded.roughness = 0.9;
    shaded.translucency = saturate( through / color.a );
    return vec4f( light_many( shaded, input, sky_light_reaching( in.clip.xy, near, slopes ), together ),
                  saturate( there ) );
}

// How much of a texel is covered where there is still something.
const impostor_cut = 0.4;

// For the shadow maps, and the camera's depth.
@fragment
fn fs_impostor_depth( in: Billboard ) -> @builtin( frag_depth ) f32
{
    let pictures = pictures_at( in );
    var there = 0.0;
    var near = 0.0;
    if ( pictures.share < 1.0 )
    {
        there += of_picture( impostor_color, pictures.first, pictures ).a * ( 1.0 - pictures.share );
        near += of_picture( impostor_shape, pictures.first, pictures ).w * ( 1.0 - pictures.share );
    }
    if ( pictures.share > 0.0 )
    {
        there += of_picture( impostor_color, pictures.second, pictures ).a * pictures.share;
        near += of_picture( impostor_shape, pictures.second, pictures ).w * pictures.share;
    }
    if ( there < impostor_cut || dissolved( in.clip.xy ) >= unpack4x8unorm( objects[in.object].bends ).w )
    {
        discard;
    }
    let clip = frame.view_projection * vec4f( in_relief( in, near / there ), 1.0 );
    return saturate( clip.z / clip.w );
}
