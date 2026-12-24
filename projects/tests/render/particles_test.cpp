// Particles: born by rate and burst, living their time, moved by speed and
// acceleration, shown as the component says - no GPU needed -, and drawn:
// over what is behind, hidden by what stands before, glowing and lit. The
// drawing is not on the web, as gpu_test.cpp.
#include "bubble/render/particles.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
constexpr f32 cFrame = 1.0f / 60.0f;

struct Fixture
{
    AssetCatalog mCatalog;
    App mApp{ AppOptions{ .mThreads = 1 } };
    AssetRegistry mAssets{ mCatalog, AssetRegistry::AtOnce( []( const AssetId&, string_view ) {
                               return expected<string, string>( unexpected( "no such file"s ) );
                           } ),
                           mApp.GetJobs() };
    Entity mFire;

    Fixture()
    {
        mApp.AddModule( TransformModule() );
        mApp.AddModule( RenderModule( mAssets ) );
    }

    Scene Level( const Particles& particles, const Transform& placed = {} )
    {
        Scene scene;
        mFire = CreateChild( scene, scene.Root(), *Text::TryFrom( "fire" ) );
        scene.Add<Transform>( mFire, placed );
        scene.Add<Particles>( mFire, particles );
        return scene;
    }

    u32 After( World& world, f32 seconds )
    {
        for ( f32 at = 0; at < seconds - cFrame * 0.5f; at += cFrame )
            world.Frame( cFrame );
        return world.Get<ParticleWorld>().Count( mFire );
    }
};

// Straight up, each alike.
Particles Jet()
{
    return Particles{ .mRate = 60.0f,
                      .mLifetime = 1.0f,
                      .mLifetimeSpread = 0.0f,
                      .mSpread = 0.0f,
                      .mSpeed = 2.0f,
                      .mSpeedSpread = 0.0f,
                      .mFadeIn = 0.0f };
}
}

TEST_CASE( "Particles are born at their rate, live their time, and are never more than the most" )
{
    Fixture f;
    World world( f.mApp, f.Level( Jet() ) );
    CHECK( f.After( world, 0.5f ) == doctest::Approx( 30 ).epsilon( 0.07 ) );
    // As many go as are born, once the first have lived.
    CHECK( f.After( world, 2.0f ) == doctest::Approx( 60 ).epsilon( 0.05 ) );
    world.GetScene().Get<Particles>( f.mFire ).mMost = 10;
    CHECK( f.After( world, 1.5f ) == 10 );
    world.GetScene().Get<Particles>( f.mFire ).mPlaying = false;
    CHECK( f.After( world, 0.1f ) > 0 );
    CHECK( f.After( world, 1.1f ) == 0 );
}

TEST_CASE( "A burst is born at once as it begins, a duration ends it; a script's burst comes on top" )
{
    Fixture f;
    Particles blast = Jet();
    blast.mRate = 0.0f;
    blast.mBurst = 25;
    blast.mDuration = 0.1f;
    World world( f.mApp, f.Level( blast ) );
    CHECK( f.After( world, cFrame ) == 25 );
    CHECK( f.After( world, 1.2f ) == 0 );
    CHECK( f.After( world, 1.0f ) == 0 );
    world.Get<ParticleWorld>().Emit( f.mFire, 7 );
    CHECK( f.After( world, cFrame ) == 7 );
    // Off and on again, it begins anew.
    world.GetScene().Get<Particles>( f.mFire ).mPlaying = false;
    f.After( world, 1.2f );
    world.GetScene().Get<Particles>( f.mFire ).mPlaying = true;
    CHECK( f.After( world, cFrame ) == 25 );
    CHECK_THROWS_WITH_AS( world.Get<ParticleWorld>().Emit( world.GetScene().Root(), 1 ),
                          "ParticleWorld::Emit: the entity has no particles", logic_error );
}

TEST_CASE( "They fly along the entity's own up and on by the acceleration, sized and colored through their lives" )
{
    Fixture f;
    Particles jet = Jet();
    jet.mSizeStart = 1.0f;
    jet.mSizeEnd = 0.0f;
    // On its side: up is along the world's -X.
    World world( f.mApp, f.Level( jet, Transform{ .mPosition = { 5.0f, 0.0f, 0.0f },
                                                  .mRotation = { 0.0f, 0.0f, 1.5707964f } } ) );
    f.After( world, 0.5f );
    const RenderScene& scene = world.Get<RenderScene>();
    REQUIRE( scene.mParticleGroups.size() == 1 );
    const RenderParticleGroup& group = scene.mParticleGroups[0];
    REQUIRE( group.mCount == scene.mParticles.size() );
    f32 farthest = 0;
    for ( const RenderParticle& particle : scene.mParticles )
    {
        const f32 flown = 5.0f - particle.mPosition.x;
        farthest = max( farthest, flown );
        CHECK( abs( particle.mPosition.y ) < 1e-3f );
        // As far as it flew at two meters a second, so small it has grown.
        CHECK( particle.mSize == doctest::Approx( 1.0f - flown / 2.0f ).epsilon( 0.03 ) );
        CHECK( particle.mColor.a == doctest::Approx( particle.mSize ).epsilon( 0.03 ) );
        CHECK( group.mMin.x <= particle.mPosition.x );
        CHECK( group.mMax.x >= particle.mPosition.x );
    }
    CHECK( farthest == doctest::Approx( 1.0f ).epsilon( 0.05 ) );

    world.GetScene().Get<Particles>( f.mFire ).mAcceleration = vec3( 0.0f, -10.0f, 0.0f );
    f.After( world, 0.5f );
    CHECK( ranges::any_of( scene.mParticles,
                           []( const RenderParticle& particle ) { return particle.mPosition.y < -0.8f; } ) );
}

TEST_CASE( "A moving entity leaves its particles behind evenly, or takes them along when they are local" )
{
    for ( const bool local : { false, true } )
    {
        CAPTURE( local );
        Fixture f;
        Particles trail = Jet();
        trail.mRate = 600.0f;
        trail.mSpeed = 0.0f;
        trail.mFollow = local;
        World world( f.mApp, f.Level( trail ) );
        world.Frame( cFrame );
        // A meter a frame.
        for ( u32 frame = 0; frame < 10; ++frame )
        {
            world.GetScene().Get<Transform>( f.mFire ).mPosition.x += 1.0f;
            world.Frame( cFrame );
        }
        vector<f32> places;
        for ( const RenderParticle& particle : world.Get<RenderScene>().mParticles )
            places.push_back( particle.mPosition.x );
        ranges::sort( places );
        REQUIRE( places.size() > 80 );
        f32 gap = 0;
        for ( size_t at = 1; at < places.size(); ++at )
            gap = max( gap, places[at] - places[at - 1] );
        CHECK( gap < 0.3f );
        CHECK( ( places.back() - places.front() > 8.0f ) == not local );
    }
}

TEST_CASE( "A paused world's particles stand still; an editing one's go on, over again when they end" )
{
    Fixture f;
    Particles blast = Jet();
    blast.mBurst = 5;
    blast.mRate = 0.0f;
    blast.mDuration = 0.1f;
    World world( f.mApp, f.Level( blast ) );
    CHECK( f.After( world, 0.3f ) == 5 );
    world.SetPaused( true );
    CHECK( f.After( world, 3.0f ) == 5 );

    World editing( f.mApp, f.Level( blast ), WorldOptions{ .mEditing = true } );
    CHECK( f.After( editing, 0.3f ) == 5 );
    f.After( editing, 0.9f );
    CHECK( f.After( editing, 0.3f ) == 5 );
}

#ifndef __EMSCRIPTEN__
#include "render/render_fixture.hpp"

using namespace bubble::test;

namespace
{
constexpr i32 cSize = 64;

// The middle of the picture with one big still particle three meters ahead.
vec3 Middle( const Particles& particles, const function<void( RenderFixture&, Scene& )>& also = {} )
{
    RenderFixture f( cSize );
    f.mView.SetBackground( Color{ .mR = 0.0f, .mG = 0.0f, .mB = 0.5f, .mA = 1.0f } );
    Scene scene;
    const Entity eye = CreateChild( scene, scene.Root(), Make( "eye" ) );
    scene.Add<Transform>( eye );
    scene.Add<Camera>( eye );
    const Entity puff = CreateChild( scene, scene.Root(), Make( "puff" ) );
    scene.Add<Transform>( puff, Transform{ .mPosition = { 0.0f, 0.0f, -3.0f } } );
    scene.Add<Particles>( puff, particles );
    if ( also )
        also( f, scene );
    World world( f.mApp, std::move( scene ) );
    return ColorAt( f.Draw( world ), cSize, cSize / 2, cSize / 2 );
}

Particles Puff( Color color )
{
    return Particles{ .mRate = 0.0f,
                      .mBurst = 1,
                      .mLifetime = 100.0f,
                      .mSpeed = 0.0f,
                      .mSizeStart = 2.0f,
                      .mSizeEnd = 2.0f,
                      .mColorStart = color,
                      .mColorEnd = color,
                      .mFadeIn = 0.0f };
}
constexpr Color cRed{ .mR = 1.0f, .mG = 0.0f, .mB = 0.0f, .mA = 1.0f };
}

TEST_CASE( "A particle hides what is behind it, one that glows adds to it, and a wall before it hides it" )
{
    const vec3 plain = Middle( Puff( cRed ) );
    CHECK( plain.r > 0.8f );
    CHECK( plain.b < 0.15f );
    Particles fire = Puff( cRed );
    fire.mGlow = true;
    const vec3 glowing = Middle( fire );
    CHECK( glowing.r > 0.8f );
    CHECK( glowing.b > 0.4f );
    const vec3 hidden = Middle( Puff( cRed ), []( RenderFixture& f, Scene& scene ) {
        const Entity wall = CreateChild( scene, scene.Root(), Make( "wall" ) );
        scene.Add<Transform>( wall, Transform{ .mPosition = { 0.0f, 0.0f, -1.5f } } );
        scene.Add<Model>( wall,
                          Model{ .mAsset = f.ImportModel( "models/wall.glb", MakeBox( vec3( 1.0f, 1.0f, 0.1f ) ) ),
                                 .mMaterials = {},
                                 .mTint = Color{ .mR = 0.0f, .mG = 1.0f, .mB = 0.0f, .mA = 1.0f } } );
    } );
    CHECK( hidden.g > hidden.r );
}

TEST_CASE( "A particle lit by the world is dark in the dark, bright by a lamp; one that is not is bright anywhere" )
{
    const Color white;
    const auto dark = []( RenderFixture&, Scene& scene ) {
        scene.Add<Sky>( CreateChild( scene, scene.Root(), Make( "night" ) ), Sky{ .mIntensity = 0.0f } );
    };
    const auto lamp = [&]( RenderFixture& f, Scene& scene ) {
        dark( f, scene );
        const Entity entity = CreateChild( scene, scene.Root(), Make( "lamp" ) );
        scene.Add<Transform>( entity, Transform{ .mPosition = { 0.0f, 1.0f, -3.0f } } );
        scene.Add<PointLight>( entity, PointLight{ .mColor = {}, .mIntensity = 20.0f, .mRange = 10.0f } );
    };
    Particles smoke = Puff( white );
    CHECK( Middle( smoke, dark ).g > 0.8f );
    smoke.mLit = true;
    CHECK( Middle( smoke, dark ).g < 0.05f );
    CHECK( Middle( smoke, lamp ).g > 0.5f );
}
#endif
