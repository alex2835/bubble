// The lights' shadow views - the sun's cascades, the lamps' own -: where they
// look, with no GPU, and the shadows they give, on one. The drawing is not on the web, as
// gpu_test.cpp.
#include "bubble/render/shadow_views.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
constexpr f32 cAspect = 16.0f / 9.0f;
constexpr u32 cMapSize = 2048;
const vec3 cSun = glm::normalize( vec3( 0.4f, -1.0f, -0.6f ) );
const vec3 cLow( -500.0f, -2.0f, -500.0f );
const vec3 cHigh( 500.0f, 30.0f, 500.0f );

RenderCamera CameraAt( vec3 position, f32 pitch, f32 turn )
{
    return RenderCamera{ .mWorld =
                             LocalMatrix( Transform{ .mPosition = position, .mRotation = { pitch, turn, 0.0f } } ) };
}

vector<ShadowView> Cascades( const RenderCamera& camera, f32 distance = 100.0f )
{
    return CascadesOf( cSun, camera, cAspect, distance, cLow, cHigh, 4, cMapSize );
}

// Where a view has a point: across, -1 to 1, and its depth.
vec3 In( const ShadowView& view, vec3 point )
{
    return vec3( view.mViewProjection * vec4( point, 1.0f ) );
}
}

TEST_CASE( "The cascades cover what the camera sees out to the shadows' distance, the nearest the finest" )
{
    for ( const f32 turn : { 0.0f, 0.7f, 2.5f } )
    {
        const RenderCamera camera = CameraAt( vec3( 30.0f, 2.0f, -40.0f ), -0.2f, turn );
        const vector<ShadowView> views = Cascades( camera );
        REQUIRE( views.size() == 4 );
        for ( size_t at = 1; at < views.size(); ++at )
            CHECK( views[at].mTexel > views[at - 1].mTexel * 1.5f );
        // Under a centimeter underfoot, under twenty at a hundred meters.
        CHECK( views.front().mTexel < 0.01f );
        CHECK( views.back().mTexel < 0.2f );

        const f32 slope = tan( camera.mFov * 0.5f );
        for ( const f32 ahead : { 0.2f, 1.0f, 4.0f, 9.0f, 20.0f, 45.0f, 80.0f, 99.0f } )
            for ( const vec2 corner : { vec2( -1, -1 ), vec2( 1, -1 ), vec2( 1, 1 ), vec2( 0, 0 ) } )
            {
                CAPTURE( ahead );
                const vec3 seen( camera.mWorld *
                                 vec4( corner.x * slope * cAspect * ahead, corner.y * slope * ahead, -ahead, 1.0f ) );
                CHECK( ranges::any_of( views, [&]( const ShadowView& view ) {
                    const vec3 in = In( view, seen );
                    return abs( in.x ) <= 1.0f and abs( in.y ) <= 1.0f;
                } ) );
            }
    }
}

TEST_CASE( "Everything along the light is within a cascade's depth, nearer it is greater" )
{
    for ( const ShadowView& view : Cascades( CameraAt( vec3( 0.0f, 2.0f, 0.0f ), 0.0f, 0.0f ) ) )
    {
        for ( const vec3 point : { cLow, cHigh, vec3( cLow.x, cHigh.y, cHigh.z ), vec3( cHigh.x, cLow.y, cLow.z ) } )
        {
            CHECK( In( view, point ).z > 0.0f );
            CHECK( In( view, point ).z < 1.0f );
        }
        CHECK( In( view, vec3( 0.0f, 5.0f, 0.0f ) ).z > In( view, vec3( 0.0f ) ).z );
    }
}

TEST_CASE( "A camera that walks and turns moves the cascades by whole texels, their size the same" )
{
    const vector<ShadowView> first = Cascades( CameraAt( vec3( 3.0f, 2.0f, 5.0f ), 0.0f, 0.0f ) );
    const vec3 point( 1.0f, 0.0f, 2.0f );
    for ( const auto& [step, turn] :
          { pair<f32, f32>( 0.013f, 0.0f ), pair<f32, f32>( 0.4f, 0.3f ), pair<f32, f32>( 7.7f, 1.9f ) } )
    {
        const vector<ShadowView> moved = Cascades( CameraAt( vec3( 3.0f + step, 2.0f, 5.0f - step ), 0.1f, turn ) );
        for ( size_t at = 0; at < first.size(); ++at )
        {
            CHECK( moved[at].mTexel == doctest::Approx( first[at].mTexel ) );
            const vec2 texels =
                ( vec2( In( moved[at], point ) ) - vec2( In( first[at], point ) ) ) * 0.5f * f32( cMapSize );
            CHECK( glm::length( texels - glm::round( texels ) ) < 0.05f );
        }
    }
}

TEST_CASE( "The shadows' distance ends the cascades, no farther than the camera sees" )
{
    const RenderCamera camera = CameraAt( vec3( 0.0f ), 0.0f, 0.0f );
    CHECK( Cascades( camera, 20.0f ).back().mTexel < Cascades( camera, 100.0f ).back().mTexel * 0.3f );
    RenderCamera shortSighted = camera;
    shortSighted.mFar = 20.0f;
    CHECK( Cascades( shortSighted, 100.0f ).back().mTexel ==
           doctest::Approx( Cascades( camera, 20.0f ).back().mTexel ) );
}

namespace
{
RenderLight Lamp( RenderLightKind kind )
{
    return RenderLight{ .mKind = kind,
                        .mPosition = vec3( 2.0f, 3.0f, -1.0f ),
                        .mDirection = glm::normalize( vec3( 1.0f, -2.0f, 0.5f ) ),
                        .mRadiance = vec3( 1.0f ),
                        .mRange = 8.0f,
                        .mInnerCos = cos( 0.3f ),
                        .mOuterCos = cos( 0.6f ),
                        .mShadows = true };
}

// Where a lamp's view has a point, or nothing when it is out of it.
opt<vec3> TryInLamp( const ShadowView& view, vec3 point )
{
    const vec4 clip = view.mViewProjection * vec4( point, 1.0f );
    const vec3 in = vec3( clip ) / clip.w;
    if ( clip.w <= 0.0f or abs( in.x ) > 1.0f or abs( in.y ) > 1.0f or in.z < 0.0f or in.z > 1.0f )
        return nullopt;
    return in;
}
}

TEST_CASE( "A spot light's view holds its cone out to its range, nearer it is greater" )
{
    const RenderLight light = Lamp( RenderLightKind::Spot );
    const ShadowView view = SpotShadowView( light, 1024 );
    const vec3 aside = glm::normalize( glm::cross( light.mDirection, vec3( 0.0f, 1.0f, 0.0f ) ) );
    const auto at = [&]( f32 ahead, f32 angle ) {
        return light.mPosition + ( light.mDirection * cos( angle ) + aside * sin( angle ) ) * ahead;
    };
    for ( const f32 angle : { -0.6f, 0.0f, 0.6f } )
        CHECK( TryInLamp( view, at( 7.9f, angle ) ) );
    CHECK_FALSE( TryInLamp( view, at( 7.9f, 0.7f ) ) );
    CHECK_FALSE( TryInLamp( view, at( 8.1f, 0.0f ) ) );
    CHECK( TryInLamp( view, at( 2.0f, 0.0f ) )->z > TryInLamp( view, at( 4.0f, 0.0f ) )->z );
}

TEST_CASE( "A point light's six views hold every way around it, the face it lies on by its longest side" )
{
    const RenderLight light = Lamp( RenderLightKind::Point );
    const array<ShadowView, 6> views = PointShadowViews( light, 512 );
    for ( const vec3 way : { vec3( 1.0f, 0.99f, -0.99f ), vec3( -1.0f, 0.2f, 0.3f ), vec3( 0.5f, 1.0f, 0.9f ),
                             vec3( 0.0f, -1.0f, 0.0f ), vec3( -0.7f, 0.7f, 1.0f ), vec3( 0.1f, -0.99f, -1.0f ) } )
    {
        CAPTURE( way );
        const vec3 along = glm::abs( way );
        const i32 axis = along.x >= along.y and along.x >= along.z ? 0 : along.y >= along.z ? 1 : 2;
        const size_t face = static_cast<size_t>( axis * 2 + ( way[axis] < 0.0f ? 1 : 0 ) );
        CHECK( TryInLamp( views[face], light.mPosition + way * 3.0f ) );
        CHECK_FALSE( TryInLamp( views[face], light.mPosition - way * 3.0f ) );
    }
}

TEST_CASE( "A lamp's bounds hold all it lights and no more, and it reaches no box its light does not come to" )
{
    for ( const RenderLightKind kind : { RenderLightKind::Spot, RenderLightKind::Point } )
        for ( const vec3 way : { vec3( 1.0f, -2.0f, 0.5f ), vec3( 0.0f, -1.0f, 0.0f ), vec3( -1.0f, 0.1f, 3.0f ) } )
        {
            RenderLight light = Lamp( kind );
            light.mDirection = glm::normalize( way );
            CAPTURE( light.mDirection );
            const auto [low, high] = LampBounds( light );
            vec3 least( numeric_limits<f32>::max() );
            vec3 most( -numeric_limits<f32>::max() );
            const auto lights = [&]( vec3 point ) {
                const vec3 to = point - light.mPosition;
                const f32 away = glm::length( to );
                return away < light.mRange and ( kind == RenderLightKind::Point or away < 1e-3f or
                                                 glm::dot( to / away, light.mDirection ) > light.mOuterCos );
            };
            u32 wrong = 0;
            u32 dark = 0;
            u32 cut = 0;
            constexpr f32 cStep = 0.25f;
            for ( f32 x = -9.0f; x <= 9.0f; x += cStep )
                for ( f32 y = -9.0f; y <= 9.0f; y += cStep )
                    for ( f32 z = -9.0f; z <= 9.0f; z += cStep )
                    {
                        const vec3 point = light.mPosition + vec3( x, y, z );
                        // The point is a corner of the box, wherever that lies.
                        const bool reached = LampReaches( light, point, point + vec3( 0.3f, 0.5f, 0.2f ) );
                        if ( lights( point ) )
                        {
                            least = glm::min( least, point );
                            most = glm::max( most, point );
                            wrong += reached ? 0 : 1;
                        }
                        else
                        {
                            ++dark;
                            cut += reached ? 0 : 1;
                        }
                    }
            CHECK( wrong == 0 );
            CHECK( cut > dark * 8 / 10 );
            CHECK( glm::all( glm::lessThanEqual( low, least ) ) );
            CHECK( glm::all( glm::greaterThanEqual( high, most ) ) );
            CHECK( glm::all( glm::greaterThan( low, least - 2.0f * cStep ) ) );
            CHECK( glm::all( glm::lessThan( high, most + 2.0f * cStep ) ) );
        }
}

#ifndef __EMSCRIPTEN__
#include "render/render_fixture.hpp"

namespace
{
using namespace bubble::test;
constexpr i32 cSize = 64;

// How bright the ground is at the middle of the picture, seen from above:
// `aside` of a pole's foot, away from the sun, both `away` from the camera.
f32 GroundBy( RenderFixture& f, f32 aside, f32 away, f32 distance )
{
    Scene scene;
    const auto box = [&]( string_view name, vec3 position, vec3 size ) {
        const Entity entity = CreateChild( scene, scene.Root(), Make( name ) );
        scene.Add<Transform>( entity, Transform{ .mPosition = position, .mScale = size } );
        scene.Add<Model>( entity, Model{ .mAsset = f.ImportModel( "models/box.glb", MakeBox( vec3( 1.0f ) ) ),
                                         .mMaterials = {},
                                         .mTint = {} } );
    };
    // Two kilometers of ground: a map of the whole scene would have a texel
    // of a meter.
    box( "ground", vec3( 0.0f, -0.5f, 0.0f ), vec3( 2000.0f, 1.0f, 2000.0f ) );
    box( "pole", vec3( 0.0f, 1.0f, 0.0f ), vec3( 0.2f, 2.0f, 0.2f ) );
    const Entity sun = CreateChild( scene, scene.Root(), Make( "sun" ) );
    // Down and to -Z, at 45°.
    scene.Add<Transform>( sun, Transform{ .mRotation = { glm::radians( -45.0f ), 0.0f, 0.0f } } );
    scene.Add<DirectionalLight>( sun ).mShadowDistance = distance;
    const Entity eye = CreateChild( scene, scene.Root(), Make( "eye" ) );
    scene.Add<Transform>(
        eye, Transform{ .mPosition = { aside, away, -1.0f }, .mRotation = { glm::radians( -90.0f ), 0.0f, 0.0f } } );
    // A narrow view: the pole's shadow is a few pixels wide even from afar.
    scene.Add<Camera>( eye, Camera{ .mFov = min( 1.0f, 3.0f / away ) } );
    World world( f.mApp, std::move( scene ) );
    return ColorAt( f.Draw( world ), cSize, cSize / 2, cSize / 2 ).g;
}
}

TEST_CASE( "A thin pole's shadow is there underfoot and far off in a level of kilometers, and ends at its distance" )
{
    RenderFixture f( cSize );
    const f32 lit = GroundBy( f, 1.0f, 4.0f, 100.0f );
    CHECK( GroundBy( f, 0.0f, 4.0f, 100.0f ) < lit * 0.8f );
    CHECK( GroundBy( f, 0.0f, 60.0f, 100.0f ) < lit * 0.9f );
    // Past the last cascade, lit as if nothing stood there.
    CHECK( GroundBy( f, 0.0f, 60.0f, 20.0f ) == doctest::Approx( lit ).epsilon( 0.03 ) );
}

namespace
{
// A lamp two meters over the floor, a plate between them; the light of both
// kinds falls straight down.
struct LampRoom
{
    RenderFixture mDrawing{ cSize };
    World mWorld{ mDrawing.mApp, Scene() };
    Scene& mScene = mWorld.GetScene();
    Entity mEye;
    AssetId mBox = mDrawing.ImportModel( "models/box.glb", MakeBox( vec3( 1.0f ) ) );

    LampRoom()
    {
        // No sky's light, no sun.
        mScene.Add<Sky>( CreateChild( mScene, mScene.Root(), Make( "sky" ) ) ).mLight = 0.0f;
        mEye = CreateChild( mScene, mScene.Root(), Make( "eye" ) );
        mScene.Add<Transform>( mEye );
        mScene.Add<Camera>( mEye );
        Box( "floor", vec3( 0.0f, -0.5f, 0.0f ), vec3( 40.0f, 1.0f, 40.0f ) );
    }

    Entity Box( string_view name, vec3 position, vec3 size )
    {
        const Entity entity = CreateChild( mScene, mScene.Root(), Make( name ) );
        mScene.Add<Transform>( entity, Transform{ .mPosition = position, .mScale = size } );
        mScene.Add<Model>( entity, Model{ .mAsset = mBox, .mMaterials = {}, .mTint = {} } );
        return entity;
    }

    Entity Lamp( bool spot, vec3 position, bool shadows = true )
    {
        const Entity lamp = CreateChild( mScene, mScene.Root(), Make( "lamp" ) );
        mScene.Add<Transform>( lamp,
                               Transform{ .mPosition = position, .mRotation = { glm::radians( -90.0f ), 0, 0 } } );
        if ( spot )
            mScene.Add<SpotLight>( lamp ).mShadows = shadows;
        else
            mScene.Add<PointLight>( lamp ).mShadows = shadows;
        return lamp;
    }

    // How bright the floor is at a point, seen from aside, under the plate.
    f32 FloorAt( vec3 point )
    {
        // From a way off along +Z, a little over the floor.
        mScene.Get<Transform>( mEye ) =
            Transform{ .mPosition = point + vec3( 0.0f, 0.4f, 4.0f ), .mRotation = { -atan( 0.1f ), 0.0f, 0.0f } };
        return ColorAt( mDrawing.Draw( mWorld ), cSize, cSize / 2, cSize / 2 ).g;
    }
};
}

TEST_CASE( "A lamp's shadow falls under what stands in its light, and only with shadows on" )
{
    for ( const bool spot : { false, true } )
    {
        CAPTURE( spot );
        LampRoom room;
        const Entity lamp = room.Lamp( spot, vec3( 0.0f, 2.0f, 0.0f ), false );
        const Entity plate = room.Box( "plate", vec3( 0.0f, 1.0f, 0.0f ), vec3( 0.6f, 0.05f, 0.6f ) );
        const vec3 under( 0.0f );
        const vec3 beside( 1.1f, 0.0f, 0.0f );
        const f32 open = room.FloorAt( under );
        CHECK( open > 0.2f );
        if ( spot )
            room.mScene.Get<SpotLight>( lamp ).mShadows = true;
        else
            room.mScene.Get<PointLight>( lamp ).mShadows = true;
        CHECK( room.FloorAt( under ) < 0.02f );
        CHECK( room.FloorAt( beside ) > 0.1f );
        CHECK( room.mDrawing.mView.Stats().mShadowViews == ( spot ? 1 : 6 ) );
        // A plate told to cast none, and the bulb the lamp itself is in.
        room.mScene.Get<Model>( plate ).mCastsShadows = false;
        room.mScene.Add<Model>( lamp, Model{ .mAsset = room.mBox, .mMaterials = {}, .mTint = {} } );
        room.mScene.Get<Transform>( lamp ).mScale = vec3( 0.2f );
        CHECK( room.FloorAt( under ) == doctest::Approx( open ).epsilon( 0.03 ) );
    }
}

TEST_CASE( "Shadows are drawn for the nearest lamps alone, and for none whose light is out of view" )
{
    LampRoom room;
    // Ahead, each farther than the last, one of them over the point looked at.
    for ( u32 lamp = 0; lamp < 10; ++lamp )
        room.Lamp( false, vec3( 0.0f, 2.0f, -3.0f * static_cast<f32>( lamp ) ) );
    room.Lamp( true, vec3( 0.0f, 2.0f, 60.0f ) );
    room.Box( "plate", vec3( 0.0f, 1.0f, 0.0f ), vec3( 0.6f, 0.05f, 0.6f ) );
    room.FloorAt( vec3( 0.0f ) );
    CHECK( room.mDrawing.mView.Stats().mShadowViews == RendererOptions().mPointShadows * 6 );
}

TEST_CASE( "A lamp's shadow goes by and by as the lamp grows too far among many, not at once" )
{
    LampRoom room;
    room.Box( "plate", vec3( 0.0f, 1.0f, 0.0f ), vec3( 0.6f, 0.05f, 0.6f ) );
    RendererOptions options;
    options.mSpotShadows = 2;
    room.mDrawing.mRenderer.SetOptions( options );
    room.Lamp( true, vec3( 0.0f, 2.0f, 0.0f ) );
    // Behind the eye, out of its view: they count all the same.
    const Entity near = room.Lamp( true, vec3( 0.0f, 0.4f, 40.0f ) );
    const Entity other = room.Lamp( true, vec3( 0.0f, 0.4f, 40.0f ) );
    const auto under = [&]( f32 behind ) {
        room.mScene.Get<Transform>( near ).mPosition.z = 4.0f + behind;
        room.mScene.Get<Transform>( other ).mPosition.z = 4.0f + behind;
        return room.FloorAt( vec3( 0.0f ) );
    };
    const f32 dark = under( 30.0f );
    const f32 open = under( 1.0f );
    CHECK( dark < 0.02f );
    CHECK( open > 0.2f );
    // The lamp over the plate is 4.3 meters off: the nearer the others come,
    // the less of its shadow there is, a little at a time.
    f32 before = dark;
    for ( f32 behind = 6.2f; behind > 4.0f; behind -= 0.1f )
    {
        const f32 now = under( behind );
        CAPTURE( behind );
        CHECK( now >= before - 0.005f );
        CHECK( now - before < 0.2f );
        before = now;
    }
    CHECK( before == doctest::Approx( open ).epsilon( 0.03 ) );
}

TEST_CASE( "A shadow map is drawn anew only when what is in it changes" )
{
    for ( const bool spot : { false, true } )
    {
        CAPTURE( spot );
        LampRoom room;
        const Entity lamp = room.Lamp( spot, vec3( 0.0f, 2.0f, 0.0f ) );
        const Entity plate = room.Box( "plate", vec3( 0.0f, 1.0f, 0.0f ), vec3( 0.6f, 0.05f, 0.6f ) );
        const RenderStats& stats = room.mDrawing.mView.Stats();
        const vec3 under( 0.0f );
        const vec3 beside( 1.1f, 0.0f, 0.0f );
        const f32 dark = room.FloorAt( under );
        const f32 lit = room.FloorAt( beside );
        CHECK( stats.mShadowViews == ( spot ? 1 : 6 ) );
        CHECK( stats.mShadowViewsDrawn == 0 );
        CHECK( stats.mShadowDrawCalls == 0 );
        CHECK( lit > dark + 0.1f );
        // One frame, in which it moved.
        const auto next = [&] {
            room.mDrawing.Draw( room.mWorld, 1 );
            return stats.mShadowViewsDrawn;
        };
        room.mScene.Get<Transform>( plate ).mPosition.x = 0.55f;
        CHECK( next() > 0 );
        CHECK( next() == 0 );
        CHECK( room.FloorAt( beside ) < lit * 0.5f );
        CHECK( room.FloorAt( under ) > dark + 0.1f );
        // The lamp itself, a color, which casts the same, and none cast.
        room.mScene.Get<Transform>( lamp ).mPosition.x = 0.1f;
        CHECK( next() > 0 );
        CHECK( next() == 0 );
        room.mScene.Get<Model>( plate ).mTint = Color{ .mR = 1.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f };
        CHECK( next() == 0 );
        room.mScene.Get<Model>( plate ).mCastsShadows = false;
        CHECK( next() > 0 );
        CHECK( next() == 0 );
        CHECK( room.FloorAt( beside ) == doctest::Approx( lit ).epsilon( 0.1 ) );
    }
}

TEST_CASE( "A renderer told otherwise draws fewer shadows, none, and all of them again" )
{
    LampRoom room;
    room.Lamp( false, vec3( 0.0f, 2.0f, 0.0f ) );
    room.Lamp( true, vec3( 0.0f, 2.0f, 0.1f ) );
    const Entity sun = CreateChild( room.mScene, room.mScene.Root(), Make( "sun" ) );
    room.mScene.Add<Transform>( sun, Transform{ .mRotation = { glm::radians( -90.0f ), 0.0f, 0.0f } } );
    room.mScene.Add<DirectionalLight>( sun );
    room.Box( "plate", vec3( 0.0f, 1.0f, 0.0f ), vec3( 0.6f, 0.05f, 0.6f ) );
    const f32 dark = room.FloorAt( vec3( 0.0f ) );
    const u32 all = room.mDrawing.mView.Stats().mShadowViews;
    CHECK( all == RendererOptions().mShadowCascades + 1 + 6 );

    RendererOptions fewer;
    fewer.mShadowMapSize = 512;
    fewer.mShadowCascades = 2;
    fewer.mPointShadowMapSize = 256;
    room.mDrawing.mRenderer.SetOptions( fewer );
    CHECK( room.FloorAt( vec3( 0.0f ) ) == doctest::Approx( dark ).epsilon( 0.1 ) );
    CHECK( room.mDrawing.mView.Stats().mShadowViews == 2 + 1 + 6 );

    RendererOptions none;
    none.mShadowCascades = none.mSpotShadows = none.mPointShadows = 0;
    room.mDrawing.mRenderer.SetOptions( none );
    CHECK( room.FloorAt( vec3( 0.0f ) ) > dark + 0.05f );
    CHECK( room.mDrawing.mView.Stats().mShadowViews == 0 );

    room.mDrawing.mRenderer.SetOptions( RendererOptions() );
    CHECK( room.FloorAt( vec3( 0.0f ) ) == doctest::Approx( dark ).epsilon( 0.03 ) );
    CHECK( room.mDrawing.mView.Stats().mShadowViews == all );
    CHECK_THROWS_AS( room.mDrawing.mRenderer.SetOptions( RendererOptions{ .mSky = {}, .mSamples = 1 } ), logic_error );
}
#endif
