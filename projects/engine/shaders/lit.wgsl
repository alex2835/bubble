// The engine's part of every lit surface: what a material's surface() gets
// and gives, the vertex stage, and the lighting - PBR metallic-roughness:
// GGX, height-correlated Smith, Schlick's Fresnel - under every light of the
// frame, a shadowed one through its shadow map. The engine
// builds it after the material's own WGSL into one module, so the
// material's lines keep their numbers in an error.

struct Frame
{
    view_projection: mat4x4f,
    // wind.wgsl's.
    wind: Wind,
    camera_position: vec3f,
    light_count: u32,
    // The world's time in seconds.
    time: f32,
    // How much of the sky lights surfaces.
    sky_light: f32,
    sky_zone_count: u32,
    // 1 when sky_occlusion is this picture's.
    occluded: u32,
    // Words of light_bits in a cell of the view: 32 lights in each.
    light_words: u32,
    // Slices of cells for each time the distance doubles.
    light_slices: f32,
    // fog.wgsl's.
    fog: Fog,
}

// A box the sky lights otherwise: a room.
struct SkyZone
{
    // Into its own space, in the world's meters.
    to_zone: mat4x4f,
    // Half its size.
    extent: vec3f,
    // How far outside the sky is back in full.
    fade: f32,
    // Light of its own, from all around.
    color: vec3f,
    // How much of the sky's it lets in.
    light: f32,
}

struct Light
{
    position: vec3f,
    range: f32,
    direction: vec3f,
    // A spot light's cone; -1 for the others.
    inner_cos: f32,
    radiance: vec3f,
    outer_cos: f32,
    // 1 for a directional light: its direction is all there is of it.
    directional: u32,
    // Its views in shadow_views: a directional light's from the finest to the
    // widest, a spot light's one, a point light's six - +X, -X, +Y, -Y, +Z,
    // -Z; none, it casts no shadow.
    shadow_first: u32,
    shadow_count: u32,
    // How much of a lamp's light shows in the fog.
    fog_share: f32,
    // How much of its shadow is there: the farthest lamps of those that have
    // one go over to none.
    shadow_share: f32,
}

// One way a light looks at the scene: a layer of its kind's shadow map.
struct ShadowView
{
    view_projection: mat4x4f,
    // How far along its normal a surface is looked up, in the world's units:
    // about a texel, against acne; a lamp's, a meter from it.
    normal_offset: f32,
    layer: u32,
}

struct Object
{
    model: mat4x4f,
    // The inverse transpose of the model's turn and scale, for normals.
    normal: mat4x4f,
    // The model component's tint, in linear light: the surface's color is
    // multiplied by it.
    tint: vec4f,
    // Whose it is, for a click to find (pick.wgsl).
    entity: u32,
    // A skinned mesh's: where its joints' matrices start in skins.
    skin: u32,
    // Drawn once more for a decal: which of decals.
    decal: u32,
    // Its material's, a byte each: the alpha under which there is no surface,
    // how far the wind leans it, how its leaves tremble (wind.wgsl). The
    // fourth, how much of it has given way to its picture (impostor.wgsl).
    bends: u32,
}

// A material laid over the surfaces in a box, along its Z.
struct Decal
{
    // Into the box: -0.5 to 0.5 each way.
    to_box: mat4x4f,
    tint: vec4f,
    // Where it comes from, of unit length in the space of the box: the world,
    // or a skin's as it was bound.
    from_way: vec3f,
    // The cosine of the most a surface may be turned from that.
    turned_cos: f32,
    // Three numbers of its own for its material's surface().
    custom: vec3f,
}

@group( 0 ) @binding( 0 ) var<uniform> frame: Frame;
@group( 0 ) @binding( 1 ) var<storage, read> lights: array<Light>;
@group( 0 ) @binding( 2 ) var shadow_map: texture_depth_2d_array;
@group( 0 ) @binding( 3 ) var shadow_sampler: sampler_comparison;
// The largest first.
@group( 0 ) @binding( 4 ) var<storage, read> sky_zones: array<SkyZone>;
@group( 0 ) @binding( 5 ) var<storage, read> shadow_views: array<ShadowView>;
@group( 0 ) @binding( 6 ) var spot_shadow_map: texture_depth_2d_array;
@group( 0 ) @binding( 7 ) var point_shadow_map: texture_depth_2d_array;
@group( 0 ) @binding( 8 ) var<storage, read> decals: array<Decal>;
// The light in the fog (fog_volume.wgsl).
@group( 0 ) @binding( 9 ) var fog_volume: texture_3d<f32>;
@group( 0 ) @binding( 10 ) var fog_sampler: sampler;
// By cell of what the camera sees, a bit for each light that gets there.
@group( 0 ) @binding( 11 ) var<storage, read> light_bits: array<u32>;
@group( 1 ) @binding( 0 ) var<storage, read> objects: array<Object>;
// Each skinned object's joints, a matrix each: the joint's pose times its
// inverse bind, in the model's space.
@group( 1 ) @binding( 1 ) var<storage, read> skins: array<mat4x4f>;
// The sky's light (sky.wgsl): what is reflected, blurrier by level with
// roughness, and what reaches a rough surface. Group 2 is the material's.
@group( 3 ) @binding( 0 ) var sky_specular: texture_cube<f32>;
@group( 3 ) @binding( 1 ) var sky_diffuse: texture_cube<f32>;
@group( 3 ) @binding( 2 ) var sky_sampler: sampler;
// How much of the light from all around reaches what the eye sees, and 1 /
// its distance: a texel for every other pixel (occlusion.wgsl).
@group( 3 ) @binding( 3 ) var sky_occlusion: texture_2d<f32>;

// What a material's surface() is told of the point it shades.
struct SurfaceInput
{
    // In the world.
    position: vec3f,
    // In the world, of unit length; turned towards the eye on the back of a
    // two-sided surface.
    normal: vec3f,
    // From the image's top left.
    uv: vec2f,
    // From the point to the eye, of unit length.
    view: vec3f,
    // The world's time in seconds.
    time: f32,
    // Of a decal, its decal.custom: three numbers that mean what the material
    // says they do - how far a stain has spread, how dry it is. 0 on a model.
    custom: vec3f,
}

// What a material's surface() says the point is.
struct SurfaceOutput
{
    // In linear light.
    albedo: vec3f,
    // 1 is opaque; it blends only in a transparent material.
    alpha: f32,
    // In the world, of unit length.
    normal: vec3f,
    metallic: f32,
    roughness: f32,
    // Light of its own, in linear light.
    emissive: vec3f,
    // How much of the light from all around reaches it.
    occlusion: f32,
    // How much of the light on its far side comes through: a leaf's.
    translucency: f32,
}

// A white, rough dielectric with the geometry's own normal: what a
// surface() starts from.
fn surface_defaults( in: SurfaceInput ) -> SurfaceOutput
{
    var out: SurfaceOutput;
    out.albedo = vec3f( 1.0 );
    out.alpha = 1.0;
    out.normal = in.normal;
    out.metallic = 0.0;
    out.roughness = 0.5;
    out.emissive = vec3f( 0.0 );
    out.occlusion = 1.0;
    out.translucency = 0.0;
    return out;
}

// The normal a normal map gives, its texel in -1..1: X along u, Y up the
// image, Z out of the surface, as glTF has it. The surface's tangents come
// from the screen's derivatives - no tangents in the vertices - so call it
// where every pixel of a quad does: not inside a branch.
fn perturb_normal( in: SurfaceInput, tangent_normal: vec3f ) -> vec3f
{
    let dp1 = dpdx( in.position );
    let dp2 = dpdy( in.position );
    let duv1 = dpdx( in.uv );
    let duv2 = dpdy( in.uv );
    let n = in.normal;
    let dp2_across = cross( dp2, n );
    let dp1_across = cross( n, dp1 );
    let tangent = dp2_across * duv1.x + dp1_across * duv2.x;
    // v grows down the image, the map's Y up it.
    let bitangent = -( dp2_across * duv1.y + dp1_across * duv2.y );
    let longest = max( dot( tangent, tangent ), dot( bitangent, bitangent ) );
    if ( longest < 1e-20 )
    {
        return n;
    }
    // The screen's derivatives go down it, which turns both about.
    let scale = inverseSqrt( longest ) * select( -1.0, 1.0, dot( dp1, dp2_across ) > 0.0 );
    return normalize( mat3x3f( tangent * scale, bitangent * scale, n ) * tangent_normal );
}

// Where on its image a surface that has depth is looked at: its heights are
// the map's red, 1 the surface itself, 0 as far under it as `depth` says, a
// share of the image's width: a larger one is deeper too.
// From the side a hole shows its far wall, and its near edge hides the
// bottom. Called where every pixel of a quad does, as perturb_normal is.
fn sunk_uv( in: SurfaceInput, heights: texture_2d<f32>, image_sampler: sampler, depth: f32 ) -> vec2f
{
    let dp1 = dpdx( in.position );
    let dp2 = dpdy( in.position );
    let duv1 = dpdx( in.uv );
    let duv2 = dpdy( in.uv );
    let n = in.normal;
    let dp2_across = cross( dp2, n );
    let dp1_across = cross( n, dp1 );
    let turned = dot( dp1, dp2_across );
    if ( abs( turned ) < 1e-20 )
    {
        return in.uv;
    }
    // How the image goes along the surface, a meter of it.
    let along_u = ( dp2_across * duv1.x + dp1_across * duv2.x ) / turned;
    let along_v = ( dp2_across * duv1.y + dp1_across * duv2.y ) / turned;
    // How far it goes by while the eye's ray goes down to the bottom.
    let into = in.view * ( -depth / max( length( along_u ) * max( dot( in.view, n ), 0.12 ), 1e-9 ) );
    let way = vec2f( dot( along_u, into ), dot( along_v, into ) );
    let size = vec2f( textureDimensions( heights ) );
    let texels = max( length( duv1 * size ), length( duv2 * size ) );
    let level = log2( max( texels, 1.0 ) );
    // No more looks than there are pixels the image goes by.
    let pixels = length( way * size ) / max( texels, 1.0 );
    if ( pixels < 0.5 )
    {
        return in.uv;
    }
    let looks = clamp( ceil( pixels * 1.5 ), 4.0, 32.0 );
    var before = 0.0;
    var under_before = 0.0;
    for ( var look = 1.0; look <= looks; look += 1.0 )
    {
        let down = look / looks;
        let under = down - ( 1.0 - textureSampleLevel( heights, image_sampler, in.uv + way * down, level ).r );
        if ( under >= 0.0 )
        {
            // Between the last over it and the first under it.
            let share = under_before / min( under_before - under, -1e-5 );
            return in.uv + way * mix( before, down, saturate( share ) );
        }
        before = down;
        under_before = under;
    }
    return in.uv + way;
}

struct Vertex
{
    // The draw's first instance is its object.
    @builtin( instance_index ) object: u32,
    @location( 0 ) position: vec3f,
    @location( 1 ) normal: vec3f,
    @location( 2 ) uv: vec2f,
}

struct Varyings
{
    // The same to the bit in every pipeline: a decal is drawn where the
    // surface under it was.
    @builtin( position ) @invariant clip: vec4f,
    @location( 0 ) world: vec3f,
    @location( 1 ) normal: vec3f,
    @location( 2 ) uv: vec2f,
    @location( 3 ) @interpolate( flat ) object: u32,
}

@vertex
fn vs_main( vertex: Vertex ) -> Varyings
{
    let object = objects[vertex.object];
    let still = object.model * vec4f( vertex.position, 1.0 );
    let world = swayed( frame.wind, still.xyz, object.model[3].xyz, object.bends );
    var out: Varyings;
    out.clip = frame.view_projection * vec4f( world, 1.0 );
    out.world = world;
    out.normal = ( object.normal * vec4f( vertex.normal, 0.0 ) ).xyz;
    out.uv = vertex.uv;
    out.object = vertex.object;
    return out;
}

// A vertex of a skinned mesh: the joints that move it and how much.
struct SkinnedVertex
{
    @builtin( instance_index ) object: u32,
    @location( 0 ) position: vec3f,
    @location( 1 ) normal: vec3f,
    @location( 2 ) uv: vec2f,
    @location( 3 ) joints: vec4u,
    @location( 4 ) weights: vec4f,
}

// Where a skinned vertex goes: its joints' matrices, by its weights.
fn skin_of( first: u32, joints: vec4u, weights: vec4f ) -> mat4x4f
{
    return skins[first + joints.x] * weights.x + skins[first + joints.y] * weights.y +
           skins[first + joints.z] * weights.z + skins[first + joints.w] * weights.w;
}

fn posed( vertex: SkinnedVertex ) -> Varyings
{
    let object = objects[vertex.object];
    let skin = skin_of( object.skin, vertex.joints, vertex.weights );
    let world = object.model * skin * vec4f( vertex.position, 1.0 );
    var out: Varyings;
    out.clip = frame.view_projection * world;
    out.world = world.xyz;
    out.normal = ( object.normal * skin * vec4f( vertex.normal, 0.0 ) ).xyz;
    out.uv = vertex.uv;
    out.object = vertex.object;
    return out;
}

@vertex
fn vs_skinned( vertex: SkinnedVertex ) -> Varyings
{
    return posed( vertex );
}

// A skinned vertex under a decal that lies on its skin: where it was when the
// skin was bound too, which is where the decal is laid - so it bends and
// stretches with the skin rather than slides over it.
struct SkinDecalVaryings
{
    @builtin( position ) @invariant clip: vec4f,
    @location( 0 ) world: vec3f,
    @location( 1 ) normal: vec3f,
    @location( 2 ) uv: vec2f,
    @location( 3 ) @interpolate( flat ) object: u32,
    @location( 4 ) bound: vec3f,
    @location( 5 ) bound_normal: vec3f,
}

@vertex
fn vs_skin_decal( vertex: SkinnedVertex ) -> SkinDecalVaryings
{
    let at = posed( vertex );
    return SkinDecalVaryings( at.clip, at.world, at.normal, at.uv, at.object, vertex.position, vertex.normal );
}

const pi = 3.14159265;

fn distribution_ggx( n_dot_h: f32, roughness: f32 ) -> f32
{
    let a2 = roughness * roughness * roughness * roughness;
    let d = n_dot_h * n_dot_h * ( a2 - 1.0 ) + 1.0;
    return a2 / ( pi * d * d );
}

fn visibility_smith( n_dot_v: f32, n_dot_l: f32, roughness: f32 ) -> f32
{
    let a2 = roughness * roughness * roughness * roughness;
    let from_view = n_dot_l * sqrt( n_dot_v * n_dot_v * ( 1.0 - a2 ) + a2 );
    let from_light = n_dot_v * sqrt( n_dot_l * n_dot_l * ( 1.0 - a2 ) + a2 );
    return 0.5 / max( from_view + from_light, 1e-5 );
}

fn fresnel_schlick( v_dot_h: f32, f0: vec3f ) -> vec3f
{
    return f0 + ( 1.0 - f0 ) * pow( 1.0 - v_dot_h, 5.0 );
}

// How much of what a surface reflects of the sky reaches the eye: Karis's
// fit of the split sum's second term.
fn reflected_share( f0: vec3f, roughness: f32, n_dot_v: f32 ) -> vec3f
{
    let r = roughness * vec4f( -1.0, -0.0275, -0.572, 0.022 ) + vec4f( 1.0, 0.0425, 1.04, -0.04 );
    let a004 = min( r.x * r.x, exp2( -9.28 * n_dot_v ) ) * r.x + r.y;
    let scale_bias = vec2f( -1.04, 1.04 ) * a004 + r.zw;
    return f0 * scale_bias.x + scale_bias.y;
}

// How far outside a box about the origin a point is; 0 inside.
fn outside( point: vec3f, extent: vec3f ) -> f32
{
    return length( max( abs( point ) - extent, vec3f( 0.0 ) ) );
}

// The light from all around at a point besides the sky's own, and in w how
// much of the sky's is left there, by the zones it is in.
fn zones_at( world: vec3f, normal: vec3f ) -> vec4f
{
    var light = vec4f( 0.0, 0.0, 0.0, 1.0 );
    for ( var i = 0u; i < frame.sky_zone_count; i++ )
    {
        let point = ( sky_zones[i].to_zone * vec4f( world, 1.0 ) ).xyz;
        let extent = sky_zones[i].extent;
        let fade = max( sky_zones[i].fade, 0.01 );
        // Within, the zone has it all, gone in the thickness of a thin wall.
        var share = 1.0 - smoothstep( 0.0, min( fade, 0.1 ), outside( point, extent ) );
        // Farther out it is looked for in front of the surface: a wall's
        // inner side finds the room, its outer side only the open, however
        // near the box is.
        let ahead = point + ( sky_zones[i].to_zone * vec4f( normal, 0.0 ) ).xyz * fade;
        share = max( share, 1.0 - smoothstep( 0.0, fade, outside( ahead, extent ) ) );
        light = mix( light, vec4f( sky_zones[i].color, sky_zones[i].light ), share );
    }
    return light;
}

// Where a shadow view has a point of a surface: -1 to 1 across, and its depth.
fn in_shadow_view( view: u32, world: vec3f, normal: vec3f ) -> vec3f
{
    let to_view = shadow_views[view].view_projection;
    let there = to_view * vec4f( world, 1.0 );
    // A lamp's texels grow with the distance from it, which w is; the sun's
    // w is 1.
    let clip = there + to_view * vec4f( normal * shadow_views[view].normal_offset * there.w, 0.0 );
    let ndc = clip.xyz / clip.w;
    // The air goes on past the last of what casts shadows, where the map
    // ends: in the open it is lit there too.
    return vec3f( ndc.xy, max( ndc.z, 0.0 ) );
}

// How much of the light reaches it there: 3×3 lookups, each filtered by the
// sampler. Depth is reversed - nearer the light is greater - so a point is
// lit where it is at least as near as what the map holds.
fn light_in_view( map: texture_depth_2d_array, view: u32, ndc: vec3f ) -> f32
{
    let uv = ndc.xy * vec2f( 0.5, -0.5 ) + 0.5;
    let texel = 1.0 / vec2f( textureDimensions( map ) );
    var lit = 0.0;
    for ( var y = -1; y <= 1; y++ )
    {
        for ( var x = -1; x <= 1; x++ )
        {
            lit += textureSampleCompareLevel( map, shadow_sampler, uv + vec2f( f32( x ), f32( y ) ) * texel,
                                              shadow_views[view].layer, ndc.z );
        }
    }
    return lit / 9.0;
}

// A directional light's: from the finest of its views the point is in,
// going over into the next at that one's edge, and to no shadow at the last's.
fn light_through_cascades( light: Light, world: vec3f, normal: vec3f ) -> f32
{
    let end = light.shadow_first + light.shadow_count;
    for ( var view = light.shadow_first; view < end; view++ )
    {
        let ndc = in_shadow_view( view, world, normal );
        let across = max( abs( ndc.x ), abs( ndc.y ) );
        if ( across >= 1.0 )
        {
            continue;
        }
        let lit = light_in_view( shadow_map, view, ndc );
        let over = saturate( across * 10.0 - 9.0 );
        if ( over <= 0.0 )
        {
            return lit;
        }
        var beyond = 1.0;
        if ( view + 1u < end )
        {
            beyond = light_in_view( shadow_map, view + 1u, in_shadow_view( view + 1u, world, normal ) );
        }
        return mix( lit, beyond, over );
    }
    return 1.0;
}

// Which of a point light's six views a point is in.
fn lamp_face( light: Light, world: vec3f ) -> u32
{
    let away = world - light.position;
    let along = abs( away );
    if ( along.x >= along.y && along.x >= along.z )
    {
        return select( 0u, 1u, away.x < 0.0 );
    }
    if ( along.y >= along.z )
    {
        return select( 2u, 3u, away.y < 0.0 );
    }
    return select( 4u, 5u, away.z < 0.0 );
}

// A lamp's: a spot light's one view, or the one of a point light's six the
// point is in.
fn light_through_lamp( light: Light, world: vec3f, normal: vec3f ) -> f32
{
    if ( light.shadow_count == 1u )
    {
        return light_in_view( spot_shadow_map, light.shadow_first,
                              in_shadow_view( light.shadow_first, world, normal ) );
    }
    let view = light.shadow_first + lamp_face( light, world );
    return light_in_view( point_shadow_map, view, in_shadow_view( view, world, normal ) );
}

// A light as it comes to a point, its shadow aside.
struct Reaching
{
    // Towards the light, of unit length.
    direction: vec3f,
    radiance: vec3f,
}

fn light_reaching( light: Light, world: vec3f ) -> Reaching
{
    if ( light.directional == 1u )
    {
        return Reaching( -light.direction, light.radiance );
    }
    // Inverse square, brought to 0 at the range smoothly - as Unreal fades
    // its lights.
    let to_light = light.position - world;
    let distance = length( to_light );
    let direction = to_light / max( distance, 1e-4 );
    let ratio = distance / max( light.range, 1e-4 );
    let window = saturate( 1.0 - ratio * ratio * ratio * ratio );
    var radiance = light.radiance * window * window / ( distance * distance + 1.0 );
    if ( light.outer_cos > -1.0 )
    {
        radiance *= smoothstep( light.outer_cos, light.inner_cos, dot( -direction, light.direction ) );
    }
    return Reaching( direction, radiance );
}

// The cells of light_bits: across the picture, and away from the eye
// (light_grid.hpp).
const light_tiles = vec2f( 16.0, 9.0 );
const light_depths = 24.0;

// Where a point's lights begin in light_bits: go over frame.light_words of
// them, and over the bits of each.
fn lights_from( world: vec3f ) -> u32
{
    let clip = frame.view_projection * vec4f( world, 1.0 );
    let place = clip.xy / max( clip.w, 1e-4 ) * vec2f( 0.5, -0.5 ) + 0.5;
    let tile = vec2u( clamp( place * light_tiles, vec2f( 0.0 ), light_tiles - 1.0 ) );
    let depth = max( clip.w, 1.0 );
    let slice = select( u32( min( 1.0 + log2( depth ) * frame.light_slices, light_depths - 1.0 ) ), 0u, clip.w < 1.0 );
    return ( ( slice * u32( light_tiles.y ) + tile.y ) * u32( light_tiles.x ) + tile.x ) * frame.light_words;
}

// How much of it its shadow maps let through.
fn light_through( light: Light, world: vec3f, normal: vec3f ) -> f32
{
    if ( light.shadow_count == 0u )
    {
        return 1.0;
    }
    if ( light.directional == 1u )
    {
        return light_through_cascades( light, world, normal );
    }
    return mix( 1.0, light_through_lamp( light, world, normal ), light.shadow_share );
}

// 1 / the distance of a point along the way the camera looks.
fn sky_nearness( world: vec3f ) -> f32
{
    let m = frame.view_projection;
    return 1.0 / max( dot( vec4f( m[0].w, m[1].w, m[2].w, m[3].w ), vec4f( world, 1.0 ) ), 1e-4 );
}

// How much of the light from all around the things about it let to a pixel:
// the map's four texels nearest, of those that are on its surface. None of
// them - it is transparent, or thinner than a texel -, all of it. `near` is
// the pixel's nearness, `slopes` how that changes from a pixel to the next.
fn sky_light_reaching( pixel: vec2f, near: f32, slopes: vec2f ) -> f32
{
    if ( frame.occluded == 0u )
    {
        return 1.0;
    }
    let at = ( pixel - 0.5 ) * 0.5;
    let first = floor( at );
    let last = vec2i( textureDimensions( sky_occlusion ) ) - 1;
    var sum = 0.0;
    var whole = 0.0;
    for ( var i = 0u; i < 4u; i++ )
    {
        let texel = first + vec2f( f32( i & 1u ), f32( i >> 1u ) );
        let away = texel - at;
        let there = textureLoad( sky_occlusion, clamp( vec2i( texel ), vec2i( 0 ), last ), 0 ).rg;
        let on = saturate( 1.0 - abs( there.g - near - dot( slopes, away * 2.0 ) ) / ( near * 0.05 ) );
        let share = on * ( 1.0 - abs( away.x ) ) * ( 1.0 - abs( away.y ) );
        sum += there.r * share;
        whole += share;
    }
    return select( 1.0, sum / max( whole, 1e-4 ), whole > 1e-3 );
}

// What a surface() is told at a point of a mesh.
fn input_at( in: Varyings, front: bool, uv: vec2f ) -> SurfaceInput
{
    var input: SurfaceInput;
    input.position = in.world;
    input.normal = normalize( in.normal ) * select( -1.0, 1.0, front );
    input.uv = uv;
    input.view = normalize( frame.camera_position - in.world );
    input.time = frame.time;
    return input;
}

// From where to where a ray is in a box about the origin, no farther than
// `distance`; the first is not under the second when it misses it.
fn within_box( start: vec3f, direction: vec3f, extent: vec3f, distance: f32 ) -> vec2f
{
    // Along a side, it is met very far off.
    let way = select( direction, vec3f( 1e-6 ), abs( direction ) < vec3f( 1e-6 ) );
    let one = ( -extent - start ) / way;
    let other = ( extent - start ) / way;
    let enters = min( one, other );
    let leaves = max( one, other );
    return vec2f( max( max( enters.x, max( enters.y, enters.z ) ), 0.0 ),
                  min( min( leaves.x, min( leaves.y, leaves.z ) ), distance ) );
}

const most_rooms = 8u;

// What the zones a ray goes through change of the fog's own light, `open`
// under the sky: a room's air has as much of it as the room lets in, and the
// room's own. Without this a dark room is veiled in the sky behind its walls.
// The sky itself, seen from a room, is left as it is (sky.wgsl): there the
// fog's light and the sky's are about the same.
fn fog_in_rooms( direction: vec3f, distance: f32, open: vec3f ) -> vec3f
{
    let eye = frame.camera_position;
    var change = vec3f( 0.0 );
    // The zones the ray goes through. The last of them count over the ones
    // before, so they come first and what is theirs is taken once.
    var rooms: array<vec2f, most_rooms>;
    var room_count = 0u;
    for ( var left = frame.sky_zone_count; left > 0u && room_count < most_rooms; left-- )
    {
        let i = left - 1u;
        let start = ( sky_zones[i].to_zone * vec4f( eye, 1.0 ) ).xyz;
        let way = ( sky_zones[i].to_zone * vec4f( direction, 0.0 ) ).xyz;
        let room = within_box( start, way, sky_zones[i].extent, distance );
        if ( room.x >= room.y )
        {
            continue;
        }
        var here = fog_between( frame.fog, eye.y, direction, room );
        for ( var k = 0u; k < room_count; k++ )
        {
            let both = vec2f( max( room.x, rooms[k].x ), min( room.y, rooms[k].y ) );
            if ( both.x < both.y )
            {
                here -= fog_between( frame.fog, eye.y, direction, both );
            }
        }
        change += ( sky_zones[i].color - open * ( 1.0 - sky_zones[i].light ) ) * max( here, 0.0 );
        rooms[room_count] = room;
        room_count++;
    }
    return change;
}

// The fog between the eye and a point: what it adds, and the share it hides.
fn fog_to( world: vec3f ) -> vec4f
{
    if ( frame.fog.density <= 0.0 )
    {
        return vec4f( 0.0 );
    }
    let away = world - frame.camera_position;
    let distance = max( length( away ), 1e-4 );
    let direction = away / distance;
    var behind = vec3f( 0.0 );
    if ( frame.fog.from_sky > 0.0 )
    {
        // The sky's blurred reflections.
        behind = textureSampleLevel( sky_specular, sky_sampler, fog_backdrop( direction ), 1.0 ).rgb;
    }
    let clip = frame.view_projection * vec4f( world, 1.0 );
    let uv = clip.xy / max( clip.w, 1e-4 ) * vec2f( 0.5, -0.5 ) + 0.5;
    let air = fog_air( fog_volume, fog_sampler, frame.fog, uv, distance );
    var fogged = fog_before( frame.fog, frame.camera_position.y, direction, distance, behind, air );
    if ( frame.sky_zone_count > 0u )
    {
        var open = mix( frame.fog.color, behind, frame.fog.from_sky );
        if ( frame.fog.volume <= 0.0 )
        {
            // The sun's glow knows no shadows then: walls keep it out here.
            open += frame.fog.glow * fog_phase( dot( direction, frame.fog.to_sun ) );
        }
        fogged = vec4f( max( fogged.rgb + fog_in_rooms( direction, distance, open ), vec3f( 0.0 ) ), fogged.w );
    }
    return fogged;
}

// The light a surface sends to the eye, through the fog. `from_sky` is how
// much of the light from all around gets to it (sky_light_reaching).
fn light_surface( shaded: SurfaceOutput, input: SurfaceInput, from_sky: f32 ) -> vec3f
{
    return light_many( shaded, input, from_sky, 1.0 );
}

// The same of what is many surfaces in a pixel, a crown far off: `together` is
// how long the mean of their normals is, 1 when they all look one way.
fn light_many( shaded: SurfaceOutput, input: SurfaceInput, from_sky: f32, together: f32 ) -> vec3f
{
    let apart = 0.25 * ( 1.0 - together * together );
    let n = normalize( shaded.normal );
    let v = input.view;
    let roughness = clamp( shaded.roughness, 0.04, 1.0 );
    let n_dot_v = max( dot( n, v ), 1e-4 );
    let f0 = mix( vec3f( 0.04 ), shaded.albedo, shaded.metallic );
    let diffuse_color = shaded.albedo * ( 1.0 - shaded.metallic );

    let last_level = f32( textureNumLevels( sky_specular ) - 1u );
    let reflected =
        textureSampleLevel( sky_specular, sky_sampler, reflect( -v, n ), roughness * last_level ).rgb;
    let around = textureSampleLevel( sky_diffuse, sky_sampler, n, 0.0 ).rgb;
    let zones = zones_at( input.position, input.normal );
    let sky_share = frame.sky_light * zones.w;
    var color = ( ( around * sky_share + zones.rgb ) * diffuse_color +
                  ( reflected * sky_share + zones.rgb ) * reflected_share( f0, roughness, n_dot_v ) ) *
                    shaded.occlusion * from_sky +
                shaded.emissive;
    let first_light = lights_from( input.position );
    for ( var word = 0u; word < frame.light_words; word++ )
    {
        for ( var left = light_bits[first_light + word]; left != 0u; left &= left - 1u )
        {
            let i = word * 32u + firstTrailingBit( left );
            let light = lights[i];
            let reaching = light_reaching( light, input.position );
            let l = reaching.direction;
            var radiance = reaching.radiance;
            let n_dot_l = dot( n, l );
            // Turned away, or out of its range or its cone: no need to look for a
            // shadow.
            if ( ( n_dot_l <= 0.0 && shaded.translucency <= 0.0 && apart <= 0.0 ) || all( radiance <= vec3f( 0.0 ) ) )
            {
                continue;
            }
            radiance *= light_through( light, input.position, input.normal );
            // How much of it they face, on average: the cosine for one, a
            // quarter for a ball of them.
            let mean = n_dot_l * together;
            let faced = 0.5 * ( mean + sqrt( mean * mean + apart ) );
            if ( shaded.translucency > 0.0 )
            {
                // From behind, and more of it to who looks at the light.
                let through = ( faced - mean ) * 0.7 + pow( saturate( dot( -v, l ) ), 4.0 ) * 0.5;
                color += diffuse_color / pi * radiance * through * shaded.translucency;
            }
            if ( faced <= 0.0 )
            {
                continue;
            }
            let h = normalize( l + v );
            let fresnel = fresnel_schlick( saturate( dot( v, h ) ), f0 );
            let specular = distribution_ggx( saturate( dot( n, h ) ), roughness ) *
                           visibility_smith( n_dot_v, max( n_dot_l, 0.0 ), roughness ) * fresnel * max( mean, 0.0 );
            let diffuse = ( 1.0 - fresnel ) * diffuse_color / pi;
            color += ( diffuse * faced + specular ) * radiance;
        }
    }
    let fogged = fog_to( input.position );
    return color * ( 1.0 - fogged.w ) + fogged.rgb;
}

@fragment
fn fs_main( in: Varyings, @builtin( front_facing ) front: bool ) -> @location( 0 ) vec4f
{
    let near = sky_nearness( in.world );
    let slopes = vec2f( dpdx( near ), dpdy( near ) );
    let input = input_at( in, front, in.uv );
    var shaded = surface( input );
    let tint = objects[in.object].tint;
    shaded.albedo *= tint.rgb;
    shaded.alpha *= tint.a;
    return vec4f( light_surface( shaded, input, sky_light_reaching( in.clip.xy, near, slopes ) ), shaded.alpha );
}

// From 0 to 1 by pixel, evenly and with no pattern to see: what is there
// where this is under a share, and what is where it is not, are one whole.
// (Jimenez's interleaved gradient noise.)
fn dissolved( pixel: vec2f ) -> f32
{
    return fract( 52.9829189 * fract( dot( floor( pixel ), vec2f( 0.06711056, 0.00583715 ) ) ) );
}

// A cut-out material's: nothing where its alpha is under the object's, and
// the edge there smooth - the alpha says how many of a pixel's samples it
// covers.
@fragment
fn fs_cutout( in: Varyings, @builtin( front_facing ) front: bool ) -> @location( 0 ) vec4f
{
    let near = sky_nearness( in.world );
    let slopes = vec2f( dpdx( near ), dpdy( near ) );
    let input = input_at( in, front, in.uv );
    var shaded = surface( input );
    let object = in.object;
    let tint = objects[object].tint;
    let alpha = shaded.alpha * tint.a;
    let bends = unpack4x8unorm( objects[object].bends );
    let there = ( alpha - bends.x ) / max( fwidth( alpha ), 1e-4 ) + 0.5;
    if ( there <= 0.0 || dissolved( in.clip.xy ) < bends.w )
    {
        discard;
    }
    shaded.albedo *= tint.rgb;
    return vec4f( light_surface( shaded, input, sky_light_reaching( in.clip.xy, near, slopes ) ), saturate( there ) );
}

// Its shadow's, and its depth's alone.
@fragment
fn fs_cutout_depth( in: Varyings, @builtin( front_facing ) front: bool )
{
    let alpha = surface( input_at( in, front, in.uv ) ).alpha * objects[in.object].tint.a;
    let bends = unpack4x8unorm( objects[in.object].bends );
    if ( alpha < bends.x || dissolved( in.clip.xy ) < bends.w )
    {
        discard;
    }
}

// The material as an impostor's picture has it (gpu_impostors): the model
// stands in the space of who takes it, with no light but what the picture is
// lit with later. Its color, and what of a texel is covered.
@fragment
fn fs_impostor_color( in: Varyings, @builtin( front_facing ) front: bool ) -> @location( 0 ) vec4f
{
    let shaded = surface( input_at( in, front, in.uv ) );
    if ( shaded.alpha < unpack4x8unorm( objects[in.object].bends ).x )
    {
        discard;
    }
    return vec4f( shaded.albedo, 1.0 );
}

// Its shape: the normal - across the picture, up it and out of it -, and how
// near it is.
@fragment
fn fs_impostor_shape( in: Varyings, @builtin( front_facing ) front: bool ) -> @location( 0 ) vec4f
{
    let shaded = surface( input_at( in, front, in.uv ) );
    if ( shaded.alpha < unpack4x8unorm( objects[in.object].bends ).x )
    {
        discard;
    }
    return vec4f( normalize( shaded.normal ) * 0.5 + 0.5, in.clip.z );
}

// How much light comes through it.
@fragment
fn fs_impostor_through( in: Varyings, @builtin( front_facing ) front: bool ) -> @location( 0 ) vec4f
{
    let shaded = surface( input_at( in, front, in.uv ) );
    if ( shaded.alpha < unpack4x8unorm( objects[in.object].bends ).x )
    {
        discard;
    }
    return vec4f( shaded.translucency, 0.0, 0.0, 1.0 );
}

// The material as a decal's: over a mesh drawn once more, where the decal's
// box has it, its image upright to one who looks along the box's -Z. The box
// is asked of `place` and `normal`, in the space it is in.
fn decal_over( in: Varyings, front: bool, place: vec3f, normal: vec3f ) -> vec4f
{
    let near = sky_nearness( in.world );
    let slopes = vec2f( dpdx( near ), dpdy( near ) );
    let decal = decals[objects[in.object].decal];
    let there = ( decal.to_box * vec4f( place, 1.0 ) ).xyz;
    // The image's edge smoothed over a pixel, as a mesh's own is.
    let inside = ( 0.5 - abs( there.xy ) ) / max( fwidth( there.xy ), vec2f( 1e-6 ) ) + 0.5;
    var input = input_at( in, front, saturate( vec2f( there.x + 0.5, 0.5 - there.y ) ) );
    input.custom = decal.custom;
    var shaded = surface( input );
    shaded.albedo *= decal.tint.rgb;

    let facing = dot( normal, decal.from_way ) - decal.turned_cos;
    shaded.alpha *= decal.tint.a * saturate( inside.x ) * saturate( inside.y ) *
                    // Gone at the box's ends rather than cut off there.
                    ( 1.0 - smoothstep( 0.4, 0.5, abs( there.z ) ) ) *
                    saturate( facing / clamp( 1.0 - decal.turned_cos, 1e-3, 0.1 ) );
    if ( shaded.alpha <= 0.0 )
    {
        discard;
    }
    return vec4f( light_surface( shaded, input, sky_light_reaching( in.clip.xy, near, slopes ) ), shaded.alpha );
}

@fragment
fn fs_decal( in: Varyings, @builtin( front_facing ) front: bool ) -> @location( 0 ) vec4f
{
    return decal_over( in, front, in.world, normalize( in.normal ) * select( -1.0, 1.0, front ) );
}

@fragment
fn fs_skin_decal( in: SkinDecalVaryings, @builtin( front_facing ) front: bool ) -> @location( 0 ) vec4f
{
    return decal_over( Varyings( in.clip, in.world, in.normal, in.uv, in.object ), front, in.bound,
                       normalize( in.bound_normal ) * select( -1.0, 1.0, front ) );
}
