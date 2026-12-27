// The view's cells and the lights that get to each: none is left out of where
// it lights, with no GPU, and the shader finds the cells the lights were put
// in, on one. The drawing is not on the web, as gpu_test.cpp.
#include "bubble/core/random.hpp"
#include "bubble/render/light_grid.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
constexpr f32 cAspect = 16.0f / 9.0f;

vec3 AnyWay( Random& random )
{
    vec3 way( 0.0f );
    while ( glm::length( way ) < 0.1f )
        way = vec3( random.Range( -1, 1 ), random.Range( -1, 1 ), random.Range( -1, 1 ) );
    return glm::normalize( way );
}

// Lamps all about, near and far, of every breadth, a sun among them.
vector<RenderLight> ManyLights( Random& random, size_t count )
{
    vector<RenderLight> lights;
    for ( size_t at = 0; at < count; ++at )
    {
        RenderLight light{ .mKind = at % 3 == 0 ? RenderLightKind::Point : RenderLightKind::Spot,
                           .mPosition = AnyWay( random ) * random.Range( 0.0f, 60.0f ),
                           .mDirection = AnyWay( random ),
                           .mRadiance = vec3( 1.0f ),
                           .mRange = random.Range( 0.5f, 25.0f ) };
        if ( light.mKind == RenderLightKind::Spot )
        {
            light.mOuterCos = cos( random.Range( 0.05f, 1.7f ) );
            light.mInnerCos = min( light.mOuterCos + 0.05f, 1.0f );
        }
        lights.push_back( light );
    }
    lights[count / 2].mKind = RenderLightKind::Directional;
    return lights;
}

bool Lights( const RenderLight& light, vec3 point )
{
    if ( light.mKind == RenderLightKind::Directional )
        return true;
    const vec3 away = point - light.mPosition;
    const f32 distance = glm::length( away );
    return distance < light.mRange and
           ( light.mKind == RenderLightKind::Point or glm::dot( away, light.mDirection ) > light.mOuterCos * distance );
}
}

TEST_CASE( "A cell of the light grid has every light that gets to any point of it" )
{
    Random random( 7 );
    u32 lit = 0;
    u64 asked = 0, kept = 0;
    for ( u32 view = 0; view < 8; ++view )
    {
        const vector<RenderLight> lights = ManyLights( random, 90 );
        const RenderCamera camera{ .mWorld = LocalMatrix( Transform{
                                       .mPosition = AnyWay( random ) * 20.0f,
                                       .mRotation = { random.Range( -1.4f, 1.4f ), random.Range( -3, 3 ), 0 } } ),
                                   .mFov = random.Range( 0.5f, 1.6f ) };
        LightGrid grid;
        MakeLightGrid( grid, lights, camera, cAspect );
        REQUIRE( grid.mWords == 3 );
        REQUIRE( grid.mBits.size() == size_t{ LightGrid::cCells } * 3 );
        const f32 slope = tan( camera.mFov * 0.5f );
        u32 missed = 0;
        for ( u32 point = 0; point < 4000; ++point )
        {
            const vec2 place( random.Float(), random.Float() );
            // As many near as far.
            const f32 depth = exp2( random.Range( -3.0f, 7.0f ) );
            const vec3 seen( camera.mWorld * vec4( ( place.x * 2 - 1 ) * slope * cAspect * depth,
                                                   ( 1 - place.y * 2 ) * slope * depth, -depth, 1.0f ) );
            const u32 cell = grid.CellOf( place, depth );
            REQUIRE( cell < LightGrid::cCells );
            for ( u32 light = 0; light < lights.size(); ++light )
            {
                const bool has = grid.Has( cell, light );
                ++asked;
                kept += has ? 1 : 0;
                if ( not Lights( lights[light], seen ) )
                    continue;
                ++lit;
                missed += has ? 0 : 1;
            }
        }
        CAPTURE( view );
        CHECK( missed == 0 );
    }
    // And few that do not.
    CHECK( lit > 40000 );
    CHECK( kept < asked / 5 );
    CHECK( kept < u64{ lit } * 3 );
}

TEST_CASE( "A light grid of no lights has no words, and one of a sun alone has it everywhere" )
{
    LightGrid grid;
    MakeLightGrid( grid, {}, RenderCamera{}, cAspect );
    CHECK( grid.mWords == 0 );
    CHECK( grid.mBits.empty() );
    const array<RenderLight, 1> sun{ RenderLight{} };
    MakeLightGrid( grid, sun, RenderCamera{}, cAspect );
    CHECK( grid.mWords == 1 );
    CHECK( ranges::all_of( grid.mBits, []( u32 bits ) { return bits == 1u; } ) );
}

#ifndef __EMSCRIPTEN__
#include "render_fixture.hpp"

using namespace bubble::test;

namespace
{
constexpr i32 cSize = 64;

// A floor of a black room seen from ten meters over it, small lamps close
// above it.
struct LampFloor
{
    RenderFixture mDrawing{ cSize };
    World mWorld{ mDrawing.mApp, Scene() };
    Scene& mScene = mWorld.GetScene();
    u32 mLamps = 0;

    explicit LampFloor( u32 dark = 0, f32 darkRange = 1.0f )
    {
        mScene.Add<Sky>( Child( "sky" ) ).mLight = 0.0f;
        const Entity eye = Child( "eye" );
        mScene.Add<Transform>(
            eye, Transform{ .mPosition = { 0.0f, 10.0f, 0.0f }, .mRotation = { glm::radians( -90.0f ), 0.0f, 0.0f } } );
        mScene.Add<Camera>( eye );
        for ( u32 lamp = 0; lamp < dark; ++lamp )
            Lamp( vec3( 0.0f, 1.0f, 0.0f ), darkRange, 0.0f );
        const Entity floor = Child( "floor" );
        mScene.Add<Transform>( floor, Transform{ .mPosition = { 0, -0.5f, 0 }, .mScale = { 40, 1, 40 } } );
        mScene.Add<Model>( floor, Model{ .mAsset = mDrawing.ImportModel( "models/box.glb", MakeBox( vec3( 1.0f ) ) ),
                                         .mMaterials = {},
                                         .mTint = {} } );
    }

    Entity Child( string_view name ) { return CreateChild( mScene, mScene.Root(), Make( name ) ); }

    void Lamp( vec3 position, f32 range, f32 intensity )
    {
        const Entity lamp = Child( format( "lamp_{}", mLamps++ ) );
        mScene.Add<Transform>( lamp, Transform{ .mPosition = position } );
        mScene.Add<PointLight>(
            lamp, PointLight{ .mColor = Color(), .mIntensity = intensity, .mRange = range, .mShadows = false } );
    }
};
}

TEST_CASE( "A lamp lights what is under it wherever in the picture it is, and nothing far from it" )
{
    for ( const vec2 corner : { vec2( -1, -1 ), vec2( 1, -1 ), vec2( 1, 1 ), vec2( -1, 1 ), vec2( 0, 0 ) } )
    {
        CAPTURE( corner.x );
        CAPTURE( corner.y );
        LampFloor room;
        room.Lamp( vec3( corner.x * 4.0f, 1.0f, corner.y * 4.0f ), 2.5f, 20.0f );
        const vector<u8> picture = room.mDrawing.Draw( room.mWorld );
        // Four meters aside, ten away, half of 60 degrees.
        const f32 pixels = 4.0f / ( 10.0f * tan( glm::radians( 30.0f ) ) ) * static_cast<f32>( cSize / 2 );
        const i32 x = cSize / 2 + static_cast<i32>( corner.x * pixels );
        const i32 y = cSize / 2 + static_cast<i32>( corner.y * pixels );
        CHECK( ColorAt( picture, cSize, x, y ).g > 0.3f );
        const i32 far = corner.x == 0 ? 2 : cSize / 2;
        CHECK( ColorAt( picture, cSize, far, far ).g < 0.01f );
    }
}

TEST_CASE( "The picture is the same however the light grid is cut and whichever word a lamp's bit is in" )
{
    const auto drawn = []( u32 dark, f32 darkRange ) {
        LampFloor room( dark, darkRange );
        Random random( 3 );
        for ( u32 lamp = 0; lamp < 40; ++lamp )
            room.Lamp( vec3( random.Range( -5, 5 ), random.Range( 0.3f, 6.0f ), random.Range( -5, 5 ) ),
                       random.Range( 1.0f, 5.0f ), 6.0f );
        return room.mDrawing.Draw( room.mWorld );
    };
    const vector<u8> plain = drawn( 0, 1.0f );
    CHECK( ranges::max( plain ) > 100 );
    CHECK( drawn( 30, 1.0f ) == plain );
    // The last slice as far as the camera sees.
    CHECK( drawn( 1, 900.0f ) == plain );
}
#endif
