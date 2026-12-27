#pragma once
#include "bubble/assets/asset_id.hpp"
#include "bubble/audio/acoustics.hpp"
#include "bubble/core/name.hpp"
#include "bubble/scene/entity.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/math.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/types/string.hpp"
#include "bubble/world/module.hpp"

namespace bubble
{
class AssetRegistry;

// ---- sounds -------------------------------------------------------------------

// A sound's samples as a voice reads them: a short one decoded whole when it
// loads, a long one - music - kept as its file and decoded as it plays.
struct SoundData
{
    u32 mChannels = 0;
    u32 mSampleRate = 0;
    f64 mSeconds = 0;
    // Interleaved f32: a decoded sound.
    vector<f32> mFrames;
    // The loudest sample still to come, from each cLeftStep on: a shot's
    // long tail is nothing well before it ends. Empty for a streamed one.
    vector<f32> mLeft;
    // The file as it is: a streamed one.
    string mEncoded;
};

// A .wav, .flac or .mp3 as the registry keeps it. Its data is shared: a
// voice playing it holds it, so a reload does not take it from under the
// voice.
struct SoundAsset
{
    Ref<const SoundData> mData;
};

constexpr string_view cSoundKind = "sound";
// Seconds between the entries of SoundData::mLeft.
constexpr f64 cLeftStep = 0.05;

struct SoundInfo
{
    u32 mChannels = 0;
    u32 mSampleRate = 0;
    f64 mSeconds = 0;
};

// What a file holds, if it is a sound miniaudio decodes: what the importer
// checks a file with.
expected<SoundInfo, string> TryProbeSound( string_view bytes );
// The import cache's form of a sound: whether it streams, and the file.
string WriteSoundAsset( string_view file, bool stream );
// Teaches the registry sounds: <id>.sound in the import cache.
void RegisterSoundLoader( AssetRegistry& registry );

// ---- the device ---------------------------------------------------------------

// The process's audio: the device and the mix - buses under the master,
// their volumes the player's settings - and the ears worlds are heard
// with. One a process, made by the app before its worlds and gone after.
// Offline it has no device, and what it mixes is read with ReadFrames:
// tests.
class AudioDevice
{
public:
    // The system's default output; why not, when there is none.
    static expected<Scope<AudioDevice>, string> TryStart();
    // Stereo, mixed only when read.
    static Scope<AudioDevice> Offline( u32 sampleRate = 48000 );
    ~AudioDevice();
    AudioDevice( const AudioDevice& ) = delete;
    AudioDevice& operator=( const AudioDevice& ) = delete;

    // music, sfx, ui and voice; master is the mix of them all.
    span<const Name> Buses() const;
    bool HasBus( Name bus ) const;
    // From 0, silent; master too. A bus there is not is a logic_error.
    void SetBusVolume( Name bus, f32 volume );
    f32 BusVolume( Name bus ) const;
    // The player's own on top, 1 until set: what is heard is the game's mix
    // times it, so a game that quiets its music for a scene does not lose
    // what the player chose.
    void SetPlayerVolume( Name bus, f32 volume );
    // "music, sfx, ui, voice", for messages.
    string BusNames() const;

    // Offline: the next `frames` frames of the mix, interleaved stereo.
    vector<f32> ReadFrames( u32 frames );
    // A browser starts audio only once the page saw a gesture: the app
    // calls this on input. Elsewhere the device runs already.
    void Resume();

    struct Impl;
    Impl& GetImpl() { return *mImpl; }

private:
    explicit AudioDevice( Scope<Impl> impl );
    Scope<Impl> mImpl;
};

// ---- components ---------------------------------------------------------------

// A sound an entity makes: through its bus, from where the entity is - or,
// not spatial, the same everywhere: music, a click.
struct AudioSource
{
    AssetId mSound;
    Name mBus = "sfx"_n;
    f32 mVolume = 1;
    f32 mPitch = 1;
    bool mLoop = false;
    // Plays as soon as it is in the world and its sound is in.
    bool mAutoplay = true;
    bool mSpatial = true;
    // Full volume nearer than the first, quieter as it goes - as the rolloff
    // says: natural, squared, linear -, and nothing past the second.
    f32 mMinDistance = 1;
    f32 mMaxDistance = 50;
    Name mRolloff = "natural"_n;
    // Its share of the room's echo. One that is not spatial has none: it is
    // not in the room.
    f32 mEcho = 1;
};

// How a spatial sound grows quieter between its distances. Natural: fast
// near, as sound does, tapered to nothing; squared: slower; linear: evenly.
enum class Rolloff : u8
{
    Natural,
    Squared,
    Linear,
};

// The rolloff a name says, or what names there are.
expected<Rolloff, string> TryRolloff( Name name );
// A spatial sound's share of its volume `distance` from where it is heard:
// whole nearer than `minDistance`, nothing from `maxDistance` on, between
// them as `rolloff` says.
f32 DistanceGain( Rolloff rolloff, f32 distance, f32 minDistance, f32 maxDistance );

// Where a world is heard from: the first entity with an active one; with
// none, the first camera.
struct AudioListener
{
    bool mActive = true;
};

// What a world plays at once, at most: past it, the quietest gives way - by
// what is left of it to hear, so a tail that has all but died goes first.
constexpr u32 cMaxVoices = 64;

// How far a sound played at a place carries: an audio_source's distances.
struct SoundReach
{
    f32 mMinDistance = 1;
    f32 mMaxDistance = 50;
};

// A world's audio as the rest of the engine asks it: a service.
class AudioWorld
{
public:
    virtual ~AudioWorld() = default;

    // A sound once, through `bus`; at `position` when one is given, else
    // the same everywhere. It plays when its sound is in - dropped if that
    // takes a second; dropped too when the world has no room for it. `pitch`
    // times as high and as quick: a little otherwise each time, a shot or a
    // step heard over and over is not the same one. `reach` is for one with a
    // position: a shot carries farther than a step.
    virtual void PlaySound( const AssetId& sound,
                            f32 volume,
                            Name bus,
                            opt<vec3> position,
                            f32 pitch = 1.0f,
                            SoundReach reach = {} ) = 0;
    // An audio_source's sound, from the start; false for an entity with none.
    virtual bool TryPlay( Entity source ) = 0;
    virtual bool TryStop( Entity source ) = 0;
    virtual bool Playing( Entity source ) const = 0;
    virtual u32 Voices() const = 0;
    // The ears deafened, by a blast: all but the ui dull and far, and a
    // ringing, for `seconds` until they hear again. Of two, the worse.
    virtual void Deafen( f32 strength, f32 seconds ) = 0;
    // How the place answers where the world is heard from.
    virtual RoomSound Room() const = 0;
    // Not audible: no voice plays - a prefab's preview. Audible by default.
    virtual void SetAudible( bool audible ) = 0;
    virtual AudioDevice& Device() = 0;
};

// audio_source, audio_listener, acoustics and echo_zone, played through `device`, which outlives
// every world; voices go with a world's snapshot and start again from the
// scene after it is restored.
ModuleType AudioModule( AssetRegistry& assets, AudioDevice& device );
}
