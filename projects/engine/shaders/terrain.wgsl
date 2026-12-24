// A terrain's material: four layers, each a color, its map and a normal map,
// laid over the ground by the shares its points have of them. Where two meet
// the brighter grains of each stand over the other's darker ones, so that
// stones come out of grass rather than fade into it. A cliff takes its images
// from beside: from above they would run down it in streaks.

struct Material
{
    color_1: vec4f, // @color @default( 0.42, 0.5, 0.24, 1 )
    color_2: vec4f, // @color @default( 0.5, 0.4, 0.29, 1 )
    color_3: vec4f, // @color @default( 0.78, 0.7, 0.52, 1 )
    color_4: vec4f, // @color @default( 0.47, 0.46, 0.45, 1 )
    roughness: vec4f, // @default( 0.95, 0.95, 0.95, 0.9 )
    normal_scale: vec4f, // @default( 1, 1, 1, 1 )
    // Meters an image goes across.
    tile: f32, // @default( 4 )
}

@group( 2 ) @binding( 0 ) var<uniform> material: Material;
@group( 2 ) @binding( 1 ) var material_sampler: sampler;
@group( 2 ) @binding( 2 ) var shares_map: texture_2d<f32>;
@group( 2 ) @binding( 3 ) var color_map_1: texture_2d<f32>;
@group( 2 ) @binding( 4 ) var color_map_2: texture_2d<f32>;
@group( 2 ) @binding( 5 ) var color_map_3: texture_2d<f32>;
@group( 2 ) @binding( 6 ) var color_map_4: texture_2d<f32>;
@group( 2 ) @binding( 7 ) var normal_map_1: texture_2d<f32>; // @default( normal )
@group( 2 ) @binding( 8 ) var normal_map_2: texture_2d<f32>; // @default( normal )
@group( 2 ) @binding( 9 ) var normal_map_3: texture_2d<f32>; // @default( normal )
@group( 2 ) @binding( 10 ) var normal_map_4: texture_2d<f32>; // @default( normal )

fn terrain_random( at: vec2f ) -> f32
{
    let p = fract( at * vec2f( 0.1031, 0.1030 ) );
    let q = p + dot( p, p.yx + 33.33 );
    return fract( ( q.x + q.y ) * q.x );
}

fn terrain_noise( at: vec2f ) -> f32
{
    let corner = floor( at );
    let f = at - corner;
    let s = f * f * ( 3.0 - 2.0 * f );
    return mix( mix( terrain_random( corner ), terrain_random( corner + vec2f( 1.0, 0.0 ) ), s.x ),
                mix( terrain_random( corner + vec2f( 0.0, 1.0 ) ), terrain_random( corner + vec2f( 1.0, 1.0 ) ), s.x ),
                s.y );
}

// How the images lie at a point: from above, and from beside where it is
// steep.
struct TerrainLay
{
    normal: vec3f,
    // Of the three ways - along X, down Y, along Z -, how much of each.
    ways: vec3f,
    at: vec3f,
    across: vec3f,
    down: vec3f,
}

struct TerrainLayer
{
    color: vec4f,
    // Added to the ground's normal, in the world.
    bend: vec3f,
}

fn terrain_layer( share: f32, color_map: texture_2d<f32>, normal_map: texture_2d<f32>, lay: TerrainLay ) -> TerrainLayer
{
    var out: TerrainLayer;
    if ( share < 0.002 )
    {
        return out;
    }
    if ( lay.ways.y > 0.0 )
    {
        out.color = textureSampleGrad( color_map, material_sampler, lay.at.xz, lay.across.xz, lay.down.xz ) * lay.ways.y;
        let bent = textureSampleGrad( normal_map, material_sampler, lay.at.xz, lay.across.xz, lay.down.xz ).xy * 2.0 - 1.0;
        out.bend = vec3f( bent.x, 0.0, -bent.y ) * lay.ways.y;
    }
    if ( lay.ways.x > 0.0 )
    {
        let turned = vec2f( 1.0, -1.0 );
        let across = lay.across.zy * turned;
        let down = lay.down.zy * turned;
        out.color += textureSampleGrad( color_map, material_sampler, lay.at.zy * turned, across, down ) * lay.ways.x;
        let bent = textureSampleGrad( normal_map, material_sampler, lay.at.zy * turned, across, down ).xy * 2.0 - 1.0;
        out.bend += vec3f( 0.0, bent.y, bent.x ) * lay.ways.x;
    }
    if ( lay.ways.z > 0.0 )
    {
        let turned = vec2f( 1.0, -1.0 );
        let across = lay.across.xy * turned;
        let down = lay.down.xy * turned;
        out.color += textureSampleGrad( color_map, material_sampler, lay.at.xy * turned, across, down ) * lay.ways.z;
        let bent = textureSampleGrad( normal_map, material_sampler, lay.at.xy * turned, across, down ).xy * 2.0 - 1.0;
        out.bend += vec3f( bent.x, bent.y, 0.0 ) * lay.ways.z;
    }
    return out;
}

fn surface( in: SurfaceInput ) -> SurfaceOutput
{
    var out = surface_defaults( in );
    var lay: TerrainLay;
    lay.at = in.position / material.tile;
    lay.across = dpdx( lay.at );
    lay.down = dpdy( lay.at );
    let steep = smoothstep( 0.25, 0.45, 1.0 - in.normal.y );
    let beside = pow( abs( in.normal.xz ), vec2f( 4.0 ) ) + 1e-6;
    // A way that would hardly show is not taken at all.
    let ways = vec3f( steep * beside.x / ( beside.x + beside.y ), 1.0 - steep, steep * beside.y / ( beside.x + beside.y ) );
    let taken = max( ways - 0.05, vec3f( 0.0 ) );
    lay.ways = taken / ( taken.x + taken.y + taken.z );

    let painted = textureSample( shares_map, material_sampler, in.uv );
    let first = terrain_layer( painted.x, color_map_1, normal_map_1, lay );
    let second = terrain_layer( painted.y, color_map_2, normal_map_2, lay );
    let third = terrain_layer( painted.z, color_map_3, normal_map_3, lay );
    let fourth = terrain_layer( painted.w, color_map_4, normal_map_4, lay );
    let colors = mat4x4f( first.color, second.color, third.color, fourth.color );
    let bright = vec4f( 0.3, 0.59, 0.11, 0.0 ) * colors;
    let over = painted * ( 0.5 + bright );
    let top = max( max( over.x, over.y ), max( over.z, over.w ) );
    let kept = max( over - top * 0.5, vec4f( 0.0 ) );
    let shares = kept / max( kept.x + kept.y + kept.z + kept.w, 1e-5 );

    // Lighter and darker patches, larger than an image, which hide that it
    // goes over and over.
    let patches = terrain_noise( in.position.xz / 9.0 ) * 0.5 + terrain_noise( in.position.xz / 37.0 ) * 0.5;
    let color = colors[0] * material.color_1 * shares.x + colors[1] * material.color_2 * shares.y +
                colors[2] * material.color_3 * shares.z + colors[3] * material.color_4 * shares.w;
    out.albedo = color.rgb * ( 0.85 + 0.3 * patches );
    out.roughness = dot( material.roughness, shares );
    let scales = material.normal_scale * shares;
    out.normal = normalize( in.normal + first.bend * scales.x + second.bend * scales.y + third.bend * scales.z +
                            fourth.bend * scales.w );
    return out;
}
