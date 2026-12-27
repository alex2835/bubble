// The standard material: PBR metallic-roughness as glTF has it. A color and
// its map, metallic and roughness and their map (blue and green), a normal
// map, ambient occlusion (red), emission and its map. The maps are images
// imported as sRGB for colors - the color and emission maps - and as data
// for the rest. Translucency is a leaf's: the light that comes through it.
// With a depth - a share of the image's width - and a height map - red, white
// the surface itself, black that deep - it is seen into from the side: a
// bullet's hole, joints of bricks.

struct Material
{
    base_color: vec4f, // @color @default( 1, 1, 1, 1 )
    emissive: vec3f, // @color @default( 0, 0, 0 )
    metallic: f32, // @default( 0 )
    roughness: f32, // @default( 0.5 )
    normal_scale: f32, // @default( 1 )
    occlusion_strength: f32, // @default( 1 )
    emissive_strength: f32, // @default( 1 )
    translucency: f32, // @default( 0 )
    depth: f32, // @default( 0 )
}

@group( 2 ) @binding( 0 ) var<uniform> material: Material;
@group( 2 ) @binding( 1 ) var material_sampler: sampler;
@group( 2 ) @binding( 2 ) var base_color_map: texture_2d<f32>;
@group( 2 ) @binding( 3 ) var metallic_roughness_map: texture_2d<f32>;
@group( 2 ) @binding( 4 ) var normal_map: texture_2d<f32>; // @default( normal )
@group( 2 ) @binding( 5 ) var occlusion_map: texture_2d<f32>;
@group( 2 ) @binding( 6 ) var emissive_map: texture_2d<f32>;
@group( 2 ) @binding( 7 ) var height_map: texture_2d<f32>;

// Of an image shifted by its depth, as blurred as it would be with none: next
// to each other two pixels may be far apart on it.
fn looked_at( map: texture_2d<f32>, in: SurfaceInput, uv: vec2f ) -> vec4f
{
    if ( material.depth > 0.0 )
    {
        return textureSampleGrad( map, material_sampler, uv, dpdx( in.uv ), dpdy( in.uv ) );
    }
    return textureSample( map, material_sampler, uv );
}

fn surface( in: SurfaceInput ) -> SurfaceOutput
{
    var out = surface_defaults( in );
    var uv = in.uv;
    if ( material.depth > 0.0 )
    {
        uv = sunk_uv( in, height_map, material_sampler, material.depth );
    }
    let base = looked_at( base_color_map, in, uv ) * material.base_color;
    out.albedo = base.rgb;
    out.alpha = base.a;
    let metallic_roughness = looked_at( metallic_roughness_map, in, uv );
    out.metallic = material.metallic * metallic_roughness.b;
    out.roughness = material.roughness * metallic_roughness.g;
    let tangent_normal = looked_at( normal_map, in, uv ).xyz * 2.0 - 1.0;
    out.normal = perturb_normal( in, vec3f( tangent_normal.xy * material.normal_scale, tangent_normal.z ) );
    let occlusion = looked_at( occlusion_map, in, uv ).r;
    out.occlusion = mix( 1.0, occlusion, material.occlusion_strength );
    out.emissive = material.emissive * material.emissive_strength *
                   looked_at( emissive_map, in, uv ).rgb;
    out.translucency = material.translucency;
    return out;
}
