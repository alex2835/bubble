// The light in the fog: how much of the sun's and of the lamps' it sends to
// the eye, where their shadows let it - the shafts through a window, a
// lamp's cone. The view out to fog.volume meters is cut into cells, and each
// has in it all the light sent from the eye to its far side: what is seen
// through fog looks its own up (fog_air). Built after lit.wgsl and fog.wgsl,
// whose lights and shadow maps these are.

struct Volume
{
    // The way a point of the screen looks.
    screen_to_direction: mat4x4f,
    // How much of the lamps' light the fog sends on.
    lamp_glow: f32,
}

@group( 2 ) @binding( 0 ) var<uniform> volume: Volume;
@group( 2 ) @binding( 1 ) var air: texture_storage_3d<rgba16float, write>;

// lit.wgsl is of a material's; there is none here.
fn surface( in: SurfaceInput ) -> SurfaceOutput
{
    return surface_defaults( in );
}

// Whether the light gets to a point of the air: one lookup, a cell has eight
// such points.
fn light_in_view_once( map: texture_depth_2d_array, view: u32, ndc: vec3f ) -> f32
{
    return textureSampleCompareLevel( map, shadow_sampler, ndc.xy * vec2f( 0.5, -0.5 ) + 0.5,
                                      shadow_views[view].layer, ndc.z );
}

fn light_to_air( light: Light, world: vec3f ) -> f32
{
    if ( light.shadow_count == 0u )
    {
        return 1.0;
    }
    if ( light.directional == 1u )
    {
        for ( var view = light.shadow_first; view < light.shadow_first + light.shadow_count; view++ )
        {
            let ndc = in_shadow_view( view, world, vec3f( 0.0 ) );
            if ( max( abs( ndc.x ), abs( ndc.y ) ) < 1.0 )
            {
                return light_in_view_once( shadow_map, view, ndc );
            }
        }
        return 1.0;
    }
    if ( light.shadow_count == 1u )
    {
        return mix( 1.0, light_in_view_once( spot_shadow_map, light.shadow_first,
                                             in_shadow_view( light.shadow_first, world, vec3f( 0.0 ) ) ),
                    light.shadow_share );
    }
    let view = light.shadow_first + lamp_face( light, world );
    return mix( 1.0, light_in_view_once( point_shadow_map, view, in_shadow_view( view, world, vec3f( 0.0 ) ) ),
                light.shadow_share );
}

const most_lamps = 16u;
const points = 8u;
// Where the points looked at are in a cell, from the nearest on: no two in a
// row or a column.
const across = array<vec2f, points>( vec2f( 0.0625, -0.1875 ), vec2f( -0.0625, 0.1875 ), vec2f( 0.3125, 0.0625 ),
                                     vec2f( -0.1875, -0.3125 ), vec2f( -0.3125, 0.3125 ), vec2f( -0.4375, -0.0625 ),
                                     vec2f( 0.1875, 0.4375 ), vec2f( 0.4375, -0.4375 ) );

// Whether a lamp may light anything of the air not farther than `around` from a
// place: a cell is asked for once, before its points are, since most of them
// are past the light of most lamps.
fn lamp_gets_near( lamp: u32, place: vec3f, around: f32 ) -> bool
{
    let away = place - lights[lamp].position;
    let apart = length( away );
    let reach = lights[lamp].range + around;
    if ( apart > reach )
    {
        return false;
    }
    let outer = lights[lamp].outer_cos;
    if ( outer <= 0.0 )
    {
        return true;
    }
    // How far from the cone's side, and from its tip behind the lamp.
    let along = dot( away, lights[lamp].direction );
    let aside = sqrt( max( apart * apart - along * along, 0.0 ) );
    return along > -around && aside * outer - along * sqrt( 1.0 - outer * outer ) < around;
}

fn direction_at( place: vec2f ) -> vec3f
{
    let point = volume.screen_to_direction * vec4f( place.x * 2.0 - 1.0, 1.0 - place.y * 2.0, 1.0, 1.0 );
    return normalize( point.xyz / point.w );
}

@compute @workgroup_size( 8, 8 )
fn cs_main( @builtin( global_invocation_id ) id: vec3u )
{
    let size = textureDimensions( air );
    if ( id.x >= size.x || id.y >= size.y )
    {
        return;
    }
    let eye = frame.camera_position;
    let cell = 1.0 / vec2f( size.xy );
    let centre = ( vec2f( id.xy ) + 0.5 ) * cell;
    let direction = direction_at( centre );
    var ways: array<vec3f, points>;
    for ( var i = 0u; i < points; i++ )
    {
        ways[i] = direction_at( centre + across[i] * cell );
    }

    // Half a cell across, a meter from the eye.
    let half_cell = 0.5 * distance( direction_at( centre - 0.5 * cell ), direction_at( centre + 0.5 * cell ) );

    // The sun, and the lamps whose light the column goes through: with too
    // many of them, those it has the most of.
    var sun = frame.light_count;
    var lamps: array<u32, most_lamps>;
    var strengths: array<f32, most_lamps>;
    var lamp_count = 0u;
    for ( var i = 0u; i < frame.light_count; i++ )
    {
        if ( lights[i].directional == 1u )
        {
            sun = min( sun, i );
            continue;
        }
        let to_lamp = lights[i].position - eye;
        let nearest = direction * clamp( dot( to_lamp, direction ), 0.0, frame.fog.volume );
        let apart = distance( to_lamp, nearest );
        if ( volume.lamp_glow * lights[i].fog_share <= 0.0 || apart >= lights[i].range * 1.02 )
        {
            continue;
        }
        // About what the column gets of it: 0 as it comes to its range.
        let ratio = apart / lights[i].range;
        let radiance = lights[i].radiance;
        let strength = max( radiance.r, max( radiance.g, radiance.b ) ) * lights[i].fog_share *
                       saturate( 1.0 - ratio * ratio ) / ( apart + 1.0 );
        var place = lamp_count;
        if ( lamp_count < most_lamps )
        {
            lamp_count++;
        }
        else
        {
            place = 0u;
            for ( var k = 1u; k < most_lamps; k++ )
            {
                if ( strengths[k] < strengths[place] )
                {
                    place = k;
                }
            }
            if ( strengths[place] >= strength )
            {
                continue;
            }
        }
        lamps[place] = i;
        strengths[place] = strength;
    }
    let sun_light = frame.fog.glow * fog_phase( dot( direction, frame.fog.to_sun ) );
    let sunny = sun < frame.light_count && any( sun_light > vec3f( 0.0 ) );

    var sent = vec3f( 0.0 );
    var near = 0.0;
    var hidden = 0.0;
    for ( var slice = 0u; slice < size.z; slice++ )
    {
        // Thinner near the eye.
        let share = f32( slice + 1u ) / f32( size.z );
        let far = frame.fog.volume * share * share;
        let hidden_there = fog_share( frame.fog, eye.y, direction, far );
        let here = hidden_there - hidden;
        if ( here > 0.0 )
        {
            var light = vec3f( 0.0 );
            if ( sunny )
            {
                var lit = 0.0;
                for ( var i = 0u; i < points; i++ )
                {
                    lit += light_to_air( lights[sun], eye + ways[i] * mix( near, far, ( f32( i ) + 0.5 ) / f32( points ) ) );
                }
                light += sun_light * lit / f32( points );
            }
            let middle = eye + direction * ( 0.5 * ( near + far ) );
            let around = 0.5 * ( far - near ) + half_cell * far;
            for ( var at = 0u; at < lamp_count; at++ )
            {
                if ( !lamp_gets_near( lamps[at], middle, around ) )
                {
                    continue;
                }
                let lamp = lights[lamps[at]];
                // The light itself changes little over a cell, its shadow at
                // once: the light is taken twice, on either side of the
                // middle, the shadow at every point.
                var reached = vec3f( 0.0 );
                for ( var part = 0u; part < 2u; part++ )
                {
                    let i = 2u + part * 3u;
                    let reaching = light_reaching( lamp, eye + ways[i] * mix( near, far, ( f32( i ) + 0.5 ) / f32( points ) ) );
                    if ( all( reaching.radiance <= vec3f( 0.0 ) ) )
                    {
                        continue;
                    }
                    var through = 1.0;
                    if ( lamp.shadow_count > 0u )
                    {
                        through = 0.0;
                        for ( var k = part * 4u; k < part * 4u + 4u; k++ )
                        {
                            let there = eye + ways[k] * mix( near, far, ( f32( k ) + 0.5 ) / f32( points ) );
                            through += 0.25 * light_to_air( lamp, there );
                        }
                    }
                    reached += reaching.radiance * through * fog_phase( dot( direction, reaching.direction ) );
                }
                light += reached * volume.lamp_glow * lamp.fog_share * 0.5;
            }
            sent += light * here;
        }
        textureStore( air, vec3u( id.xy, slice ), vec4f( sent, 1.0 ) );
        near = far;
        hidden = hidden_there;
    }
}
