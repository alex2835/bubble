#pragma once
// The device's insides, for the audio module: miniaudio, seen nowhere else.
#include "bubble/audio/audio.hpp"
#include <miniaudio.h>

namespace bubble
{
struct AudioDevice::Impl
{
    // In place: miniaudio's objects point into themselves.
    ma_engine mEngine{};
    vector<Name> mBuses;
    // By bus, under the engine's endpoint.
    vector<Scope<ma_sound_group>> mGroups;
    // A bus's volume as the game mixes it and as the player has it: the
    // master's first, then by bus.
    struct Volume
    {
        f32 mMix = 1;
        f32 mPlayer = 1;
    };
    vector<Volume> mVolumes;
    bool mOffline = false;
    bool mStarted = false;

    ~Impl();
    // Null for a bus there is not.
    ma_sound_group* TryGroup( Name bus );
    // Where the bus is in mVolumes; one there is not is a logic_error.
    size_t VolumeOf( Name bus ) const;
    // The two of them told to miniaudio.
    void ApplyVolume( size_t at );
};
}
