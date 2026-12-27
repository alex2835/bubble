// How a place sounds, heard through an offline device: an echo as long as it
// says, walls a sound comes through and goes round, the way it has through
// the air, ears deafened by a blast.
#include "bubble/audio/audio.hpp"
#include "bubble/import/import_cache.hpp"
#include "bubble/import/script_importer.hpp"
#include "bubble/physics/physics.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scripts/script_module.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/matrix.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"
#include "log_watch.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
constexpr u32 cRate = 48000;
constexpr f64 cFrame = 1.0 / 60.0;

void PutLittle( string& out, u32 value, u32 bytes )
{
    for ( u32 byte = 0; byte < bytes; ++byte )
        out.push_back( static_cast<char>( ( value >> ( 8 * byte ) ) & 0xFF ) );
}

// 16-bit mono.
string MakeWav( const vector<f32>& samples )
{
    string wav = "RIFF";
    PutLittle( wav, 36 + static_cast<u32>( samples.size() ) * 2, 4 );
    wav += "WAVEfmt ";
    PutLittle( wav, 16, 4 );
    PutLittle( wav, 1, 2 );
    PutLittle( wav, 1, 2 );
    PutLittle( wav, cRate, 4 );
    PutLittle( wav, cRate * 2, 4 );
    PutLittle( wav, 2, 2 );
    PutLittle( wav, 16, 2 );
    wav += "data";
    PutLittle( wav, static_cast<u32>( samples.size() ) * 2, 4 );
    for ( const f32 sample : samples )
        PutLittle( wav, static_cast<u32>( static_cast<u16>( static_cast<i16>( sample * 32767.0f ) ) ), 2 );
    return wav;
}

// Noise, the same each time: all pitches at once, as a shot is.
vector<f32> Noise( f32 seconds, f32 loud = 0.5f )
{
    vector<f32> samples( static_cast<size_t>( seconds * static_cast<f32>( cRate ) ) );
    u32 state = 12345;
    for ( f32& sample : samples )
    {
        state = state * 1664525u + 1013904223u;
        sample = loud * ( static_cast<f32>( state >> 8 ) / 8388608.0f - 1.0f );
    }
    return samples;
}

f32 Rms( span<const f32> samples )
{
    f64 sum = 0;
    for ( const f32 sample : samples )
        sum += static_cast<f64>( sample ) * sample;
    return samples.empty() ? 0.0f : static_cast<f32>( sqrt( sum / static_cast<f64>( samples.size() ) ) );
}

// How bright a sound is: what changes from one sample to the next against
// the whole of it.
f32 Brightness( const vector<f32>& samples )
{
    vector<f32> steps;
    for ( size_t at = 2; at < samples.size(); ++at )
        steps.push_back( samples[at] - samples[at - 2] );
    return Rms( steps ) / max( Rms( samples ), 1e-9f );
}

// Seconds in which what is left of the sound falls by sixty decibels, by the
// way it falls from five to twenty-five under its whole.
f32 SecondsToDie( const vector<f32>& samples )
{
    vector<f64> left( samples.size() / 2 + 1, 0.0 );
    for ( size_t at = samples.size() / 2; at > 0; --at )
        left[at - 1] = left[at] + static_cast<f64>( samples[at * 2 - 2] ) * samples[at * 2 - 2] +
                       static_cast<f64>( samples[at * 2 - 1] ) * samples[at * 2 - 1];
    const auto when = [&]( f64 decibels ) {
        const f64 under = left.front() * pow( 10.0, -decibels / 10.0 );
        return static_cast<f32>( ranges::find_if( left, [&]( f64 now ) { return now < under; } ) - left.begin() ) /
               static_cast<f32>( cRate );
    };
    return ( when( 25.0 ) - when( 5.0 ) ) * 3.0f;
}

struct AcousticsFixture
{
    hmap<string, string> mFiles;
    AssetCatalog mCatalog;
    Scope<AudioDevice> mDevice = AudioDevice::Offline( cRate );
    Importer mImporter = ScriptImporter();
    App mApp{ AppOptions{ .mThreads = 1 } };
    AssetRegistry mAssets{ mCatalog, AssetRegistry::AtOnce( [this]( const AssetId& assetId, string_view kind ) {
                               const auto found = mFiles.find( ImportedPath( assetId, kind ).View() );
                               if ( found == mFiles.end() )
                                   return expected<string, string>( unexpected( "no such file"s ) );
                               return expected<string, string>( found->second );
                           } ),
                           mApp.GetJobs() };
    vector<string> mRecorded;
    Scene mScene;

    AcousticsFixture()
    {
        RegisterScriptLoader( mAssets );
        RegisterSoundLoader( mAssets );
        mApp.AddModule( TransformModule() );
        mApp.AddModule(
            ScriptModule( mAssets, ScriptModuleOptions{ .mGlobals =
                                                            [this]( LuaState& lua, World& ) {
                                                                lua.Globals()["record"] = [this]( string text ) {
                                                                    mRecorded.push_back( std::move( text ) );
                                                                };
                                                            },
                                                        .mAliases = {},
                                                        .mTimeLimit = 1.0,
                                                        .mProgress = {},
                                                        .mSaves = {},
                                                        .mGameVersion = {} } ) );
        mApp.AddModule( PhysicsModule( mAssets ) );
        mApp.AddModule( AudioModule( mAssets, *mDevice ) );
    }

    AssetId AddSound( string_view path, const vector<f32>& samples )
    {
        const AssetId assetId = AssetId::Generate();
        mCatalog.Add( assetId, *AssetPath::TryFrom( path ) );
        mFiles[ImportedPath( assetId, cSoundKind ).String()] = WriteSoundAsset( MakeWav( samples ), false );
        return assetId;
    }

    Entity Place( string_view name, vec3 position )
    {
        const Entity entity = CreateChild( mScene, mScene.Root(), *Text::TryFrom( name ) );
        mScene.Add<Transform>( entity, Transform{ .mPosition = position } );
        return entity;
    }

    Entity Wall( string_view name, vec3 position, vec3 size )
    {
        const Entity entity = Place( name, position );
        mScene.Add<BoxCollider>( entity, BoxCollider{ .mSize = size } );
        return entity;
    }

    // Four walls, a floor and a ceiling round the middle of the world.
    void Room( vec3 size )
    {
        for ( const f32 side : { -1.0f, 1.0f } )
        {
            const vec3 out = ( size * 0.5f + 0.25f ) * side;
            Wall( side < 0 ? "left" : "right", vec3( out.x, 0, 0 ), vec3( 0.5f, size.y + 1, size.z + 1 ) );
            Wall( side < 0 ? "floor" : "ceiling", vec3( 0, out.y, 0 ), vec3( size.x + 1, 0.5f, size.z + 1 ) );
            Wall( side < 0 ? "front" : "back", vec3( 0, 0, out.z ), vec3( size.x + 1, size.y + 1, 0.5f ) );
        }
    }

    // Frames of the world and the mix they were heard as.
    vector<f32> Hear( World& world, f32 seconds )
    {
        vector<f32> heard;
        for ( u32 frame = 0; frame < static_cast<u32>( static_cast<f64>( seconds ) / cFrame + 0.5 ); ++frame )
        {
            mApp.GetJobs().RunMainQueue();
            world.Frame( cFrame );
            const vector<f32> mix = mDevice->ReadFrames( static_cast<u32>( cRate * cFrame ) );
            heard.insert( heard.end(), mix.begin(), mix.end() );
        }
        return heard;
    }

    // One short blow at the ears, and what is heard for a while.
    vector<f32> Blow( World& world, const AssetId& sound, f32 seconds )
    {
        // The room is there before the sound.
        (void)Hear( world, 0.2f );
        world.Get<AudioWorld>().PlaySound( sound, 1.0f, "sfx"_n, nullopt );
        return Hear( world, seconds );
    }
};
}

TEST_CASE( "An echo zone answers for as long as it says, the same in all however long" )
{
    f32 before = 0;
    for ( const f32 seconds : { 0.4f, 1.2f, 3.0f } )
    {
        CAPTURE( seconds );
        AcousticsFixture f;
        const AssetId blow = f.AddSound( "sounds/blow.wav", Noise( 0.01f ) );
        f.mScene.Add<EchoZone>(
            f.Place( "hall", vec3( 0.0f ) ),
            EchoZone{ .mSize = vec3( 12.0f, 5.0f, 9.0f ), .mWalls = "metal"_n, .mSeconds = seconds } );
        World world( f.mApp, std::move( f.mScene ) );
        const vector<f32> heard = f.Blow( world, blow, seconds * 1.2f + 0.2f );
        const span<const f32> all( heard );
        const span<const f32> tail = all.subspan( static_cast<size_t>( cRate * 0.05f ) * 2 );
        CHECK( SecondsToDie( heard ) > 0.0f );
        CHECK( SecondsToDie( vector<f32>( tail.begin(), tail.end() ) ) == doctest::Approx( seconds ).epsilon( 0.2 ) );
        // Its whole energy against the blow's own: about a quarter.
        const f32 blowEnergy = pow( Rms( all.first( 960 * 2 ) ), 2.0f ) * 960.0f;
        const f32 echoEnergy = pow( Rms( all.subspan( 960 * 2 ) ), 2.0f ) * static_cast<f32>( all.size() / 2 - 960 );
        CHECK( echoEnergy / blowEnergy > 0.05f );
        CHECK( echoEnergy / blowEnergy < 0.5f );
        // It does not come up to nothing for ever.
        CHECK( Rms( all.last( 4800 ) ) < 0.002f );
        CHECK( SecondsToDie( heard ) > before );
        before = SecondsToDie( heard );
    }
}

TEST_CASE( "With no zone and no acoustics there is no echo; the ui and what is not in the room have none" )
{
    AcousticsFixture f;
    const AssetId blow = f.AddSound( "sounds/blow.wav", Noise( 0.01f ) );
    const auto after = [&]( bool zone, Name bus ) {
        Scene scene;
        if ( zone )
            scene.Add<EchoZone>( CreateChild( scene, scene.Root(), *Text::TryFrom( "hall" ) ) );
        World world( f.mApp, std::move( scene ) );
        (void)f.Hear( world, 0.2f );
        world.Get<AudioWorld>().PlaySound( blow, 1.0f, bus, nullopt );
        const vector<f32> heard = f.Hear( world, 0.4f );
        return Rms( span<const f32>( heard ).subspan( 4800 ) );
    };
    CHECK( after( false, "sfx"_n ) == 0.0f );
    CHECK( after( true, "ui"_n ) == 0.0f );
    CHECK( after( true, "music"_n ) == 0.0f );
    CHECK( after( true, "sfx"_n ) > 0.001f );
    CHECK( after( true, "voice"_n ) > 0.001f );
    // Its bus turns it down with the sound.
    f.mDevice->SetPlayerVolume( "sfx"_n, 0.0f );
    CHECK( after( true, "sfx"_n ) < 1e-6f );
}

TEST_CASE( "A room's echo is by its size and its walls: a hall's longer, a furnished one's shorter and duller" )
{
    const WallSound concrete = *TryWallSound( "concrete"_n );
    const WallSound furnished = *TryWallSound( "furnished"_n );
    const RoomSound hall = SoundOfRoom( vec3( 30.0f, 8.0f, 20.0f ), concrete );
    const RoomSound cell = SoundOfRoom( vec3( 3.0f, 2.5f, 3.0f ), concrete );
    const RoomSound living = SoundOfRoom( vec3( 5.0f, 2.7f, 4.0f ), furnished );
    CHECK( hall.mSeconds > 2.0f );
    CHECK( cell.mSeconds > 0.4f );
    CHECK( cell.mSeconds < 0.9f );
    CHECK( living.mSeconds > 0.2f );
    CHECK( living.mSeconds < 0.5f );
    CHECK( living.mBright < cell.mBright );
    CHECK( hall.mMeters > cell.mMeters * 3.0f );

    const auto wrongMaybe = TryWallSound( Name::Declare( "velvet" ) );
    REQUIRE_FALSE( wrongMaybe );
    CHECK( wrongMaybe.error() == "walls: velvet is not one of concrete, metal, wood, plaster, furnished, soft, cave" );
}

TEST_CASE( "The place itself is heard: a closed room answers, one with no ceiling less, a field not at all" )
{
    const auto room = []( bool walls, bool ceiling ) {
        AcousticsFixture f;
        f.Room( vec3( 10.0f, 4.0f, 8.0f ) );
        for ( const Entity entity : f.mScene.EntitiesWith<BoxCollider>() )
        {
            const vec3 at = f.mScene.Get<Transform>( entity ).mPosition;
            if ( ( at.y == 0.0f and not walls ) or ( at.y > 0.0f and not ceiling ) )
                f.mScene.Get<BoxCollider>( entity ).mSize = vec3( 0.01f );
        }
        f.mScene.Add<Acoustics>( f.Place( "air", vec3( 0.0f ) ) );
        World world( f.mApp, std::move( f.mScene ) );
        (void)f.Hear( world, 1.5f );
        return world.Get<AudioWorld>().Room();
    };
    const RoomSound closed = room( true, true );
    const RoomSound yard = room( true, false );
    const RoomSound field = room( false, false );
    CHECK( closed.mLevel == doctest::Approx( 0.5f ).epsilon( 0.05 ) );
    // As a zone of its size would say, near enough.
    CHECK( closed.mSeconds ==
           doctest::Approx( SoundOfRoom( vec3( 10.0f, 4.0f, 8.0f ), *TryWallSound( "concrete"_n ) ).mSeconds )
               .epsilon( 0.3 ) );
    CHECK( yard.mLevel < closed.mLevel * 0.8f );
    CHECK( yard.mSeconds < closed.mSeconds * 0.5f );
    CHECK( field.mLevel < 0.02f );
}

TEST_CASE( "Behind a wall a sound is dull and quiet; through a doorway it is heard, and from there" )
{
    // The listener at the middle looks along -Z; the sound is behind a wall
    // there, 6 meters off, and the wall has a doorway far on the right.
    const auto heard = []( bool wall, bool doorway, f32 muffle ) {
        AcousticsFixture f;
        const AssetId hiss = f.AddSound( "sounds/hiss.wav", Noise( 2.0f ) );
        f.mScene.Add<AudioListener>( f.Place( "ears", vec3( 0.0f, 0.0f, 0.0f ) ) );
        if ( wall )
        {
            f.Wall( "wall", vec3( -8.5f, 0.0f, -3.0f ), vec3( 20.0f, 20.0f, 0.3f ) );
            f.Wall( "beyond", vec3( 12.5f, 0.0f, -3.0f ), vec3( 20.0f, 20.0f, 0.3f ) );
            if ( not doorway )
                f.Wall( "door", vec3( 2.0f, 0.0f, -3.0f ), vec3( 1.4f, 20.0f, 0.3f ) );
        }
        const Entity radio = f.Place( "radio", vec3( 0.0f, 0.0f, -6.0f ) );
        f.mScene.Add<AudioSource>( radio, AudioSource{ .mSound = hiss, .mLoop = true, .mMinDistance = 4 } );
        f.mScene.Add<Acoustics>( f.Place( "air", vec3( 0.0f ) ),
                                 Acoustics{ .mEcho = 0, .mMuffle = muffle, .mAir = 0, .mSpeedOfSound = 0 } );
        World world( f.mApp, std::move( f.mScene ) );
        (void)f.Hear( world, 0.4f );
        return f.Hear( world, 0.3f );
    };
    const auto ear = []( const vector<f32>& mix, size_t which ) {
        vector<f32> one;
        for ( size_t at = which; at < mix.size(); at += 2 )
            one.push_back( mix[at] );
        return Rms( one );
    };
    const vector<f32> open = heard( false, false, 1.0f );
    const vector<f32> closed = heard( true, false, 1.0f );
    const vector<f32> doorway = heard( true, true, 1.0f );
    const vector<f32> ghost = heard( true, false, 0.0f );
    CHECK( Rms( closed ) < Rms( open ) * 0.25f );
    CHECK( Brightness( closed ) < Brightness( open ) * 0.3f );
    CHECK( Rms( doorway ) > Rms( closed ) * 2.5f );
    CHECK( Brightness( doorway ) > Brightness( closed ) * 2.0f );
    // From straight ahead, and from the doorway on the right.
    CHECK( ear( open, 1 ) == doctest::Approx( ear( open, 0 ) ).epsilon( 0.05 ) );
    CHECK( ear( doorway, 1 ) > ear( doorway, 0 ) * 1.2f );
    CHECK( Rms( ghost ) == doctest::Approx( Rms( open ) ).epsilon( 0.02 ) );
}

TEST_CASE( "A sound on the wall it hits, or of the box that makes it, is not behind it" )
{
    AcousticsFixture f;
    const AssetId hiss = f.AddSound( "sounds/hiss.wav", Noise( 2.0f ) );
    f.mScene.Add<AudioListener>( f.Place( "ears", vec3( 0.0f ) ) );
    const Entity box = f.Wall( "box", vec3( 0.0f, 0.0f, -5.0f ), vec3( 2.0f ) );
    f.mScene.Add<AudioSource>( box, AudioSource{ .mSound = hiss, .mLoop = true, .mMinDistance = 6 } );
    f.mScene.Add<Acoustics>( f.Place( "air", vec3( 0.0f ) ),
                             Acoustics{ .mEcho = 0, .mMuffle = 1, .mAir = 0, .mSpeedOfSound = 0 } );
    World world( f.mApp, std::move( f.mScene ) );
    (void)f.Hear( world, 0.2f );
    const f32 made = Rms( f.Hear( world, 0.2f ) );
    CHECK( made > 0.1f );
    REQUIRE( world.Get<AudioWorld>().TryStop( box ) );
    (void)f.Hear( world, 0.1f );
    // Where a bullet hit its front.
    world.Get<AudioWorld>().PlaySound( hiss, 1.0f, "sfx"_n, vec3( 0.3f, 0.2f, -4.0f ), 1.0f,
                                       SoundReach{ .mMinDistance = 6, .mMaxDistance = 50 } );
    (void)f.Hear( world, 0.1f );
    CHECK( Rms( f.Hear( world, 0.2f ) ) == doctest::Approx( made ).epsilon( 0.1 ) );
}

TEST_CASE( "A far sound comes late and dull; a paused world does not lose it" )
{
    const auto shot = []( f32 meters, bool pause ) {
        AcousticsFixture f;
        const AssetId blow = f.AddSound( "sounds/blow.wav", Noise( 0.3f ) );
        f.mScene.Add<AudioListener>( f.Place( "ears", vec3( 0.0f ) ) );
        f.mScene.Add<Acoustics>( f.Place( "air", vec3( 0.0f ) ), Acoustics{ .mEcho = 0 } );
        World world( f.mApp, std::move( f.mScene ) );
        (void)f.Hear( world, 0.1f );
        world.Get<AudioWorld>().PlaySound( blow, 1.0f, "sfx"_n, vec3( 0.0f, 0.0f, -meters ), 1.0f,
                                           SoundReach{ .mMinDistance = 100, .mMaxDistance = 1000 } );
        if ( pause )
        {
            world.SetPaused( true );
            CHECK( Rms( f.Hear( world, 1.0f ) ) == 0.0f );
            world.SetPaused( false );
        }
        const vector<f32> heard = f.Hear( world, 1.0f );
        const auto first = ranges::find_if( heard, []( f32 sample ) { return abs( sample ) > 1e-4f; } );
        const vector<f32> sound( first, heard.end() );
        return pair<f32, f32>( static_cast<f32>( ( first - heard.begin() ) / 2 ) / cRate, Brightness( sound ) );
    };
    const auto [nearLate, nearBright] = shot( 3.43f, false );
    const auto [farLate, farBright] = shot( 171.5f, false );
    CHECK( nearLate < 0.03f );
    CHECK( farLate == doctest::Approx( 0.5f ).epsilon( 0.03 ) );
    CHECK( farBright < nearBright * 0.6f );
    CHECK( shot( 171.5f, true ).first < 0.05f );
}

TEST_CASE( "A blast deafens: all but the ui is dull and far under a ringing, and comes back" )
{
    AcousticsFixture f;
    const AssetId hiss = f.AddSound( "sounds/hiss.wav", Noise( 6.0f ) );
    const Entity radio = f.Place( "radio", vec3( 0.0f ) );
    f.mScene.Add<AudioSource>( radio, AudioSource{ .mSound = hiss, .mLoop = true, .mSpatial = false } );
    World world( f.mApp, std::move( f.mScene ) );
    (void)f.Hear( world, 0.1f );
    const vector<f32> before = f.Hear( world, 0.3f );
    AudioWorld& audio = world.Get<AudioWorld>();
    audio.Deafen( 1.0f, 2.0f );
    (void)f.Hear( world, 0.2f );
    const vector<f32> deaf = f.Hear( world, 0.3f );
    CHECK( Rms( deaf ) < Rms( before ) * 0.3f );
    // The ringing alone, once the radio is off.
    REQUIRE( audio.TryStop( radio ) );
    const vector<f32> ringing = f.Hear( world, 0.2f );
    CHECK( Rms( ringing ) > 0.01f );
    CHECK( Rms( ringing ) < 0.06f );
    // A menu is heard as ever.
    world.SetPaused( true );
    (void)f.Hear( world, 0.3f );
    audio.PlaySound( hiss, 1.0f, "ui"_n, nullopt );
    (void)f.Hear( world, 0.1f );
    CHECK( Rms( f.Hear( world, 0.2f ) ) == doctest::Approx( Rms( before ) ).epsilon( 0.05 ) );
    world.SetPaused( false );
    // A lesser one does not cut the worse one short.
    audio.Deafen( 0.1f, 0.1f );
    (void)f.Hear( world, 0.2f );
    REQUIRE( audio.TryPlay( radio ) );
    (void)f.Hear( world, 2.0f );
    const vector<f32> after = f.Hear( world, 0.3f );
    CHECK( Brightness( after ) == doctest::Approx( Brightness( before ) ).epsilon( 0.05 ) );
}

TEST_CASE( "From one room into another its echo becomes the other's, with no jump in the sound" )
{
    AcousticsFixture f;
    vector<f32> tone( cRate * 2 );
    for ( size_t at = 0; at < tone.size(); ++at )
        tone[at] = 0.4f * sin( 2.0f * glm::pi<f32>() * 220.0f * static_cast<f32>( at ) / cRate );
    const AssetId hum = f.AddSound( "sounds/hum.wav", tone );
    const Entity ears = f.Place( "ears", vec3( 0.0f ) );
    f.mScene.Add<AudioListener>( ears );
    f.mScene.Add<AudioSource>( ears, AudioSource{ .mSound = hum, .mLoop = true } );
    f.mScene.Add<EchoZone>( f.Place( "cell", vec3( 0.0f ) ), EchoZone{ .mSize = vec3( 3.0f ) } );
    f.mScene.Add<EchoZone>( f.Place( "hall", vec3( 20.0f, 0.0f, 0.0f ) ),
                            EchoZone{ .mSize = vec3( 30.0f, 10.0f, 30.0f ), .mWalls = "metal"_n } );
    World world( f.mApp, std::move( f.mScene ) );
    (void)f.Hear( world, 1.0f );
    const f32 cell = world.Get<AudioWorld>().Room().mSeconds;
    const auto roughest = []( const vector<f32>& heard ) {
        f32 worst = 0;
        for ( size_t at = 4; at < heard.size(); ++at )
            worst = max( worst, abs( heard[at] - 2.0f * heard[at - 2] + heard[at - 4] ) );
        return worst;
    };
    const f32 steady = roughest( f.Hear( world, 0.5f ) );
    vector<f32> walked;
    for ( u32 step = 0; step < 60; ++step )
    {
        world.GetScene().Get<Transform>( ears ).mPosition.x = static_cast<f32>( step ) * 0.2f;
        const vector<f32> heard = f.Hear( world, static_cast<f32>( cFrame ) );
        walked.insert( walked.end(), heard.begin(), heard.end() );
    }
    CHECK( world.Get<AudioWorld>().Room().mSeconds > cell * 3.0f );
    CHECK( roughest( walked ) < steady * 3.0f );
    CHECK( Rms( walked ) < 0.9f );
}

TEST_CASE( "Scripts hear the room they are in and deafen; walls of a kind there is not are said once" )
{
    AcousticsFixture f;
    const string source = R"(
function on_update( self, dt )
    local room = audio.room()
    record( string.format( "%.1f %s", room.seconds, tostring( room.level > 0.4 ) ) )
    audio.deafen( 0.5, 1 )
end
)";
    const AssetPath path = *AssetPath::TryFrom( "scripts/ears.luau" );
    f.mFiles[path.String()] = source;
    const AssetId script = AssetId::Generate();
    f.mCatalog.Add( script, path );
    REQUIRE( TryImportAsset( ProjectFiles::InMemory( f.mFiles ), f.mImporter, path, script, Json( Json::Object() ) ) );
    f.mScene.Add<Script>( f.Place( "ears", vec3( 0.0f ) ),
                          Script{ .mAsset = script, .mProps = Value( Value::Record{} ) } );
    f.mScene.Add<EchoZone>( f.Place( "hall", vec3( 0.0f ) ),
                            EchoZone{ .mWalls = Name::Declare( "velvet" ), .mSeconds = 1.5f } );
    const LogWatch log;
    World world( f.mApp, std::move( f.mScene ) );
    (void)f.Hear( world, 0.3f );
    REQUIRE_FALSE( f.mRecorded.empty() );
    CHECK( f.mRecorded.back() == "1.5 true" );
    CHECK( log.Saw( LogLevel::Error, { "audio: walls: velvet is not one of concrete, metal" } ) );
}
