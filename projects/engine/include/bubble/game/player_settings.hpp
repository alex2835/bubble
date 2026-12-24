#pragma once
#include "bubble/input/action_map.hpp"
#include "bubble/input/input_event.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/math.hpp"
#include "bubble/types/opt_ref.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/types/string.hpp"
#include "bubble/types/utility.hpp"
#include "bubble/types/variant.hpp"
#include "bubble/world/module.hpp"

namespace bubble
{
class AudioDevice;
class Input;

// Where they are kept, beside a game's saves.
constexpr string_view cPlayerSettingsFile = "settings.json";

using SettingValue = variant<bool, f32, string>;

// A setting as every game has it: its name, what it is until the player
// says otherwise - its type too -, a number's range, a text's choices.
struct PlayerSetting
{
    string_view mName;
    SettingValue mDefault;
    f32 mMin = 0;
    f32 mMax = 1;
    vector<string> mChoices;
};

// What a player sets for themselves, whatever the level: the display, the
// picture's quality, how loud it is, the mouse, and the keys the project's
// actions are bound to. One a process, outliving its worlds; whoever runs
// the game reads it, applies it - Changes says when - and keeps it between
// games, as a file beside the saves. Scripts reach it as `settings`.
class PlayerSettings
{
public:
    PlayerSettings();

    // language, fullscreen, vsync, render_scale, shadows, antialiasing,
    // ambient_occlusion, light_shafts, grass, mouse_sensitivity, volume_master and one for each bus.
    static span<const PlayerSetting> All();

    // The languages the game has, by code, beside "auto": what "language" may
    // be. One chosen that is not among them goes back to auto.
    void SetLanguages( vector<string> languages );
    // What a text setting may be; empty for any other.
    vector<string> ChoicesOf( const PlayerSetting& setting ) const;

    // The error names the settings there are.
    expected<SettingValue, string> TryGet( string_view name ) const;
    // A number out of its range goes to its nearest end; another type, or a
    // text that is none of the choices, is an error saying what it takes.
    expected<void, string> TrySet( string_view name, SettingValue value );
    // For the code that applies them: a name or a type that is wrong is a
    // logic_error.
    bool Flag( string_view name ) const;
    f32 Number( string_view name ) const;
    const string& Choice( string_view name ) const;
    // All of them as they were before the player touched any; the bindings
    // stay.
    void Reset();

    // The project's own actions, as it binds them; what the player bound
    // otherwise is forgotten.
    void SetProjectActions( ActionMap actions );
    // The same actions, in the same order, bound as the player has them.
    const ActionMap& GetActions() const { return mActions; }
    // The next key or button pressed - the mouse's for a key's binding, the
    // gamepad's for a gamepad's - takes the place of the action's binding
    // `at`; escape, or a press of the other kind, leaves it as it is. An
    // axis or a touch area cannot be bound again: an error.
    expected<void, string> TryStartRebind( string_view action, size_t at );
    bool Rebinding() const { return mWaitingMaybe.has_value(); }
    void StopRebind() { mWaitingMaybe.reset(); }
    // An event while a press is waited for, before the UI and the game see
    // it: true when it was taken. Another action that had the input gets
    // the one it replaces, so none is left with nothing.
    bool Take( const InputEvent& event );
    void ResetBindings();

    // Grows with every change of anything here.
    u64 Changes() const { return mChanges; }

    // As a file: what differs from the defaults and from the project's
    // bindings.
    string Write() const;
    // Over the defaults and the project's bindings - its actions set
    // before. What of the text cannot be taken is said, a line each, and
    // stays as it was.
    vector<string> Read( string_view text );

private:
    struct Waiting
    {
        u32 mAction = 0;
        size_t mBinding = 0;
        bool mGamepad = false;
    };

    void Bind( const ActionInput& input );
    // What a setting takes, for the error of one it does not.
    string Takes( const PlayerSetting& setting ) const;

    // By All()'s order.
    vector<SettingValue> mValues;
    vector<string> mLanguages;
    ActionMap mProject;
    ActionMap mActions;
    opt<Waiting> mWaitingMaybe;
    u64 mChanges = 0;
};

// What of the settings the input takes: the bindings and the mouse's
// sensitivity.
void ApplySettings( const PlayerSettings& settings, Input& input );

// The settings in a world: its device's volumes, and scripts'
// settings.get( name ), set( name, value ), choices( name ), reset(),
// bindings( action ), rebind( action, index ), rebinding(),
// reset_bindings(). The device outlives the world.
ModuleType PlayerSettingsModule( Ref<PlayerSettings> settings, AudioDevice& audio );
}
