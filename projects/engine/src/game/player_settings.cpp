#include "bubble/game/player_settings.hpp"
#include "bubble/audio/audio.hpp"
#include "bubble/data/json.hpp"
#include "bubble/data/value.hpp"
#include "bubble/input/input.hpp"
#include "bubble/scripts/script_api.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/project.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
namespace
{
constexpr i32 cSettingsVersion = 1;
constexpr string_view cVolume = "volume_";
constexpr string_view cLanguage = "language";

string JoinNames( span<const string> names )
{
    string joined;
    for ( const string& name : names )
        joined += ( joined.empty() ? "" : ", " ) + name;
    return joined;
}

string SettingNames()
{
    vector<string> names;
    for ( const PlayerSetting& setting : PlayerSettings::All() )
        names.emplace_back( setting.mName );
    return JoinNames( names );
}

opt<size_t> TryIndexOf( string_view name )
{
    const span<const PlayerSetting> all = PlayerSettings::All();
    const auto found = ranges::find( all, name, &PlayerSetting::mName );
    if ( found == all.end() )
        return nullopt;
    return static_cast<size_t>( found - all.begin() );
}

unexpected<string> NoSetting( string_view name )
{
    return unexpected( format( "no setting \"{}\" (settings: {})", name, SettingNames() ) );
}

// A key for a key or a mouse's button, which hands take alike; a gamepad's
// apart. An axis, an area: nothing to press.
bool Pressable( const ActionInput& input )
{
    return holds_alternative<Key>( input ) or holds_alternative<MouseButton>( input ) or
           holds_alternative<GamepadButton>( input );
}
}

span<const PlayerSetting> PlayerSettings::All()
{
    static const vector<PlayerSetting> cSettings = [] {
        vector<PlayerSetting> all;
        const auto flag = [&]( string_view name, bool on ) {
            all.push_back( PlayerSetting{ .mName = name, .mDefault = on, .mMin = 0, .mMax = 1, .mChoices = {} } );
        };
        const auto number = [&]( string_view name, f32 value, f32 least, f32 most ) {
            all.push_back(
                PlayerSetting{ .mName = name, .mDefault = value, .mMin = least, .mMax = most, .mChoices = {} } );
        };
        // The game's own languages come beside it: SetLanguages.
        all.push_back(
            PlayerSetting{ .mName = cLanguage, .mDefault = "auto"s, .mMin = 0, .mMax = 1, .mChoices = { "auto" } } );
        flag( "fullscreen", false );
        flag( "vsync", true );
        number( "render_scale", 1.0f, 0.5f, 1.5f );
        all.push_back( PlayerSetting{ .mName = "shadows",
                                      .mDefault = "high"s,
                                      .mMin = 0,
                                      .mMax = 1,
                                      .mChoices = { "off", "low", "medium", "high" } } );
        all.push_back( PlayerSetting{
            .mName = "grass", .mDefault = "high"s, .mMin = 0, .mMax = 1, .mChoices = { "low", "medium", "high" } } );
        flag( "antialiasing", true );
        flag( "ambient_occlusion", true );
        flag( "light_shafts", true );
        number( "mouse_sensitivity", 1.0f, 0.1f, 5.0f );
        // As AudioDevice has its buses.
        for ( const string_view name : { "volume_master", "volume_music", "volume_sfx", "volume_ui", "volume_voice" } )
            number( name, 1.0f, 0.0f, 1.0f );
        return all;
    }();
    return cSettings;
}

PlayerSettings::PlayerSettings()
{
    for ( const PlayerSetting& setting : All() )
        mValues.push_back( setting.mDefault );
}

void PlayerSettings::SetLanguages( vector<string> languages )
{
    if ( languages == mLanguages )
        return;
    mLanguages = std::move( languages );
    const size_t at = *TryIndexOf( cLanguage );
    if ( ranges::contains( ChoicesOf( All()[at] ), get<string>( mValues[at] ) ) )
        return;
    mValues[at] = All()[at].mDefault;
    ++mChanges;
}

vector<string> PlayerSettings::ChoicesOf( const PlayerSetting& setting ) const
{
    vector<string> choices = setting.mChoices;
    if ( setting.mName == cLanguage )
        choices.append_range( mLanguages );
    return choices;
}

string PlayerSettings::Takes( const PlayerSetting& setting ) const
{
    if ( holds_alternative<bool>( setting.mDefault ) )
        return "true or false";
    if ( holds_alternative<f32>( setting.mDefault ) )
        return format( "a number from {} to {}", setting.mMin, setting.mMax );
    return "one of " + JoinNames( ChoicesOf( setting ) );
}

expected<SettingValue, string> PlayerSettings::TryGet( string_view name ) const
{
    if ( const auto indexMaybe = TryIndexOf( name ) )
        return mValues[*indexMaybe];
    return NoSetting( name );
}

expected<void, string> PlayerSettings::TrySet( string_view name, SettingValue value )
{
    const auto indexMaybe = TryIndexOf( name );
    if ( not indexMaybe )
        return NoSetting( name );
    const PlayerSetting& setting = All()[*indexMaybe];
    const auto refuse = [&]( string_view what ) {
        return unexpected( format( "{} is {}, not {}", name, Takes( setting ), what ) );
    };
    if ( value.index() != setting.mDefault.index() )
        return refuse( holds_alternative<bool>( value )  ? "a flag"
                       : holds_alternative<f32>( value ) ? "a number"
                                                         : "a text" );
    if ( auto* number = get_if<f32>( &value ) )
    {
        if ( isnan( *number ) )
            return refuse( "nan" );
        *number = clamp( *number, setting.mMin, setting.mMax );
    }
    if ( const auto* text = get_if<string>( &value ); text and not ranges::contains( ChoicesOf( setting ), *text ) )
        return refuse( *text );
    if ( mValues[*indexMaybe] == value )
        return {};
    mValues[*indexMaybe] = std::move( value );
    ++mChanges;
    return {};
}

namespace
{
template <typename T>
const T& As( span<const SettingValue> values, string_view name )
{
    const auto indexMaybe = TryIndexOf( name );
    if ( not indexMaybe )
        throw logic_error( NoSetting( name ).error() );
    const T* value = get_if<T>( &values[*indexMaybe] );
    if ( not value )
        throw logic_error( format( "setting {} is of another type than asked", name ) );
    return *value;
}
}

bool PlayerSettings::Flag( string_view name ) const
{
    return As<bool>( mValues, name );
}

f32 PlayerSettings::Number( string_view name ) const
{
    return As<f32>( mValues, name );
}

const string& PlayerSettings::Choice( string_view name ) const
{
    return As<string>( mValues, name );
}

void PlayerSettings::Reset()
{
    for ( size_t at = 0; at < mValues.size(); ++at )
        mValues[at] = All()[at].mDefault;
    ++mChanges;
}

void PlayerSettings::SetProjectActions( ActionMap actions )
{
    mProject = std::move( actions );
    ResetBindings();
}

void PlayerSettings::ResetBindings()
{
    mActions = mProject;
    mWaitingMaybe.reset();
    ++mChanges;
}

expected<void, string> PlayerSettings::TryStartRebind( string_view action, size_t at )
{
    const auto nameMaybe = Name::TryFrom( action );
    const auto indexMaybe = nameMaybe ? mActions.TryIndexOf( *nameMaybe ) : nullopt;
    if ( not indexMaybe )
        return unexpected( format( "no action \"{}\" (actions: {})", action, mActions.Names() ) );
    const vector<ActionBinding>& bindings = mActions.List()[*indexMaybe].mBindings;
    if ( at >= bindings.size() )
        return unexpected( format( "{} has {} bindings, no number {}", action, bindings.size(), at + 1 ) );
    if ( not Pressable( bindings[at].mInput ) )
        return unexpected( format( "{}'s binding {} is an axis or a touch area: only keys and buttons are bound again",
                                   action, at + 1 ) );
    mWaitingMaybe = Waiting{ .mAction = *indexMaybe,
                             .mBinding = at,
                             .mGamepad = holds_alternative<GamepadButton>( bindings[at].mInput ) };
    return {};
}

bool PlayerSettings::Take( const InputEvent& event )
{
    if ( not mWaitingMaybe )
        return false;
    const bool gamepad = mWaitingMaybe->mGamepad;
    if ( const auto* key = get_if<KeyDown>( &event ) )
    {
        // The key that began it, held, is not the one waited for.
        if ( key->mRepeat or key->mKey == Key::Unknown )
            return true;
        if ( gamepad or key->mKey == Key::Escape )
            StopRebind();
        else
            Bind( key->mKey );
        return true;
    }
    if ( const auto* button = get_if<MouseDown>( &event ) )
    {
        if ( gamepad )
            StopRebind();
        else
            Bind( button->mButton );
        return true;
    }
    if ( const auto* button = get_if<GamepadButtonDown>( &event ) )
    {
        if ( gamepad )
            Bind( button->mButton );
        else
            StopRebind();
        return true;
    }
    if ( holds_alternative<TouchDown>( event ) )
    {
        StopRebind();
        return true;
    }
    // What goes up, moves, comes and goes is everyone's still.
    return holds_alternative<TextInput>( event ) or holds_alternative<MouseWheel>( event );
}

void PlayerSettings::Bind( const ActionInput& input )
{
    const Waiting waiting = *mWaitingMaybe;
    mWaitingMaybe.reset();
    const ActionInput before = mActions.List()[waiting.mAction].mBindings[waiting.mBinding].mInput;
    if ( before == input )
        return;
    for ( u32 action = 0; action < mActions.List().size(); ++action )
    {
        vector<ActionBinding> bindings = mActions.List()[action].mBindings;
        for ( size_t at = 0; at < bindings.size(); ++at )
            if ( action == waiting.mAction and at == waiting.mBinding )
                bindings[at].mInput = input;
            else if ( bindings[at].mInput == input )
                bindings[at].mInput = before;
        mActions.SetBindings( action, std::move( bindings ) );
    }
    ++mChanges;
}

string PlayerSettings::Write() const
{
    Json::Object file;
    file.push_back( Json::Member{ .mKey = "version", .mValue = Json( f64{ cSettingsVersion } ) } );
    for ( size_t at = 0; at < mValues.size(); ++at )
    {
        const PlayerSetting& setting = All()[at];
        if ( mValues[at] == setting.mDefault )
            continue;
        Json value;
        if ( const auto* flag = get_if<bool>( &mValues[at] ) )
            value = Json( *flag );
        else if ( const auto* number = get_if<f32>( &mValues[at] ) )
            value = Json( WidenFloat( *number ) );
        else
            value = Json( get<string>( mValues[at] ) );
        file.push_back( Json::Member{ .mKey = string( setting.mName ), .mValue = std::move( value ) } );
    }
    Json::Object actions;
    for ( size_t at = 0; at < mActions.List().size(); ++at )
        if ( const Action& action = mActions.List()[at]; action.mBindings != mProject.List()[at].mBindings )
            actions.push_back(
                Json::Member{ .mKey = action.mName.ToString(), .mValue = WriteBindings( action.mBindings ) } );
    if ( not actions.empty() )
        file.push_back( Json::Member{ .mKey = "actions", .mValue = Json( std::move( actions ) ) } );
    return Json( std::move( file ) ).Write();
}

vector<string> PlayerSettings::Read( string_view text )
{
    for ( size_t at = 0; at < mValues.size(); ++at )
        mValues[at] = All()[at].mDefault;
    ResetBindings();
    const auto jsonMaybe = Json::TryParse( text );
    if ( not jsonMaybe )
        return { jsonMaybe.error() };
    const auto fileMaybe = jsonMaybe->TryAs<Json::Object>();
    if ( not fileMaybe )
        return { format( "a player's settings are a JSON object, not {}", jsonMaybe->Describe() ) };
    const auto versionMaybe = jsonMaybe->TryFind( "version" );
    if ( const auto numberMaybe = versionMaybe ? versionMaybe->TryAs<f64>() : OptRef<const f64>();
         not numberMaybe or *numberMaybe != cSettingsVersion )
        return { format( "this engine reads settings of version {}", cSettingsVersion ) };

    vector<string> problems;
    for ( const Json::Member& member : *fileMaybe )
    {
        const auto say = [&]( const Json& at, string_view what ) {
            problems.push_back( format( "{}: {}", at.Where(), what ) );
        };
        if ( member.mKey == "version" )
            continue;
        if ( member.mKey != "actions" )
        {
            SettingValue value;
            if ( const auto flagMaybe = member.mValue.TryAs<bool>() )
                value = *flagMaybe;
            else if ( const auto numberMaybe = member.mValue.TryAs<f64>() )
                value = static_cast<f32>( *numberMaybe );
            else if ( const auto textMaybe = member.mValue.TryAs<string>() )
                value = *textMaybe;
            else
            {
                say( member.mValue, format( "{}: not a setting's value", member.mKey ) );
                continue;
            }
            if ( const auto setMaybe = TrySet( member.mKey, std::move( value ) ); not setMaybe )
                say( member.mValue, setMaybe.error() );
            continue;
        }
        const auto actionsMaybe = member.mValue.TryAs<Json::Object>();
        if ( not actionsMaybe )
        {
            say( member.mValue, "actions is an object of name: [ binding, ... ]" );
            continue;
        }
        for ( const Json::Member& action : *actionsMaybe )
        {
            const auto nameMaybe = Name::TryFrom( action.mKey );
            const auto indexMaybe = nameMaybe ? mActions.TryIndexOf( *nameMaybe ) : nullopt;
            if ( not indexMaybe )
            {
                say( action.mValue, format( "actions.{}: the game has no such action", action.mKey ) );
                continue;
            }
            auto bindingsMaybe = TryReadBindings( action.mValue, format( "actions.{}", action.mKey ) );
            if ( not bindingsMaybe )
                problems.push_back( std::move( bindingsMaybe.error() ) );
            // Bound by the project in more or fewer ways since: its own say.
            else if ( bindingsMaybe->size() != mActions.List()[*indexMaybe].mBindings.size() )
                say( action.mValue, format( "actions.{}: the game binds it otherwise now", action.mKey ) );
            else
                mActions.SetBindings( *indexMaybe, std::move( *bindingsMaybe ) );
        }
    }
    ++mChanges;
    return problems;
}

void ApplySettings( const PlayerSettings& settings, Input& input )
{
    input.SetMap( settings.GetActions() );
    input.SetMouseSensitivity( settings.Number( "mouse_sensitivity" ) );
}

// ---- in a world ---------------------------------------------------------------

namespace
{
void ApplyVolumes( const PlayerSettings& settings, AudioDevice& audio )
{
    for ( const PlayerSetting& setting : PlayerSettings::All() )
        if ( setting.mName.starts_with( cVolume ) )
            audio.SetPlayerVolume( *Name::TryFrom( setting.mName.substr( cVolume.size() ) ),
                                   settings.Number( setting.mName ) );
}

class SettingsInWorld final : public Module
{
public:
    SettingsInWorld( World& world, Ref<PlayerSettings> settings, AudioDevice& audio )
        : mSettings( std::move( settings ) )
    {
        // A press waited for by a menu of the level before.
        mSettings->StopRebind();
        ApplyVolumes( *mSettings, audio );
        world.GetServices().Add( *mSettings );
    }

private:
    Ref<PlayerSettings> mSettings;
};

LuaValue ToLua( LuaState& lua, const SettingValue& value )
{
    if ( const auto* flag = get_if<bool>( &value ) )
        return lua.Value( *flag );
    if ( const auto* number = get_if<f32>( &value ) )
        return lua.Value( WidenFloat( *number ) );
    return lua.Value( get<string>( value ) );
}

// An action's binding as scripts read it: what it is called, on what.
pair<string_view, string_view> NameOf( const ActionInput& input )
{
    if ( const auto* key = get_if<Key>( &input ) )
        return { "keyboard", KeyName( *key ) };
    if ( const auto* button = get_if<MouseButton>( &input ) )
        return { "mouse", MouseButtonName( *button ) };
    if ( const auto* axis = get_if<MouseAxis>( &input ) )
        return { "mouse", MouseAxisName( *axis ) };
    if ( const auto* button = get_if<GamepadButton>( &input ) )
        return { "gamepad", GamepadButtonName( *button ) };
    if ( const auto* axis = get_if<GamepadAxis>( &input ) )
        return { "gamepad", GamepadAxisName( *axis ) };
    return { "touch", "" };
}

void ScriptsOfSettings( ScriptApi& api, AudioDevice& audio )
{
    api.AddGlobals(
        [&audio]( LuaState& lua, World& world ) {
            LuaTable settings = lua.NewTable();
            settings["get"] = [&lua, &world]( const string& name ) {
                const auto valueMaybe = world.Get<PlayerSettings>().TryGet( name );
                if ( not valueMaybe )
                    throw LuaError( "settings.get: " + valueMaybe.error() );
                return ToLua( lua, *valueMaybe );
            };
            settings["set"] = [&world, &audio]( const string& name, const LuaValue& value ) {
                PlayerSettings& player = world.Get<PlayerSettings>();
                SettingValue wanted;
                switch ( value.Kind() )
                {
                    case LuaKind::Boolean: wanted = value.Truthy(); break;
                    case LuaKind::Number: wanted = static_cast<f32>( *value.TryAs<f64>() ); break;
                    case LuaKind::String: wanted = *value.TryAs<string>(); break;
                    default:
                        throw LuaError( format( "settings.set: {} takes a boolean, a number or a string, not {}", name,
                                                value.Describe() ) );
                }
                if ( const auto setMaybe = player.TrySet( name, std::move( wanted ) ); not setMaybe )
                    throw LuaError( "settings.set: " + setMaybe.error() );
                ApplyVolumes( player, audio );
            };
            settings["choices"] = [&lua, &world]( const string& name ) {
                const auto indexMaybe = TryIndexOf( name );
                if ( not indexMaybe )
                    throw LuaError( "settings.choices: " + NoSetting( name ).error() );
                LuaTable choices = lua.NewTable();
                for ( const string& choice :
                      world.Get<PlayerSettings>().ChoicesOf( PlayerSettings::All()[*indexMaybe] ) )
                    choices.Append( choice );
                return choices;
            };
            settings["reset"] = [&world, &audio]() {
                world.Get<PlayerSettings>().Reset();
                ApplyVolumes( world.Get<PlayerSettings>(), audio );
            };
            settings["bindings"] = [&lua, &world]( const string& action ) {
                const ActionMap& actions = world.Get<PlayerSettings>().GetActions();
                const auto nameMaybe = Name::TryFrom( action );
                const auto indexMaybe = nameMaybe ? actions.TryIndexOf( *nameMaybe ) : nullopt;
                if ( not indexMaybe )
                    throw LuaError(
                        format( "settings.bindings: no action \"{}\" (actions: {})", action, actions.Names() ) );
                LuaTable list = lua.NewTable();
                for ( const ActionBinding& binding : actions.List()[*indexMaybe].mBindings )
                {
                    const auto [device, name] = NameOf( binding.mInput );
                    LuaTable entry = lua.NewTable();
                    entry["device"] = string( device );
                    entry["input"] = string( name );
                    entry["scale"] = WidenFloat( binding.mScale );
                    entry["rebindable"] = Pressable( binding.mInput );
                    list.Append( entry );
                }
                return list;
            };
            settings["rebind"] = [&world]( const string& action, u32 index ) {
                // Counted from 1, as Luau does.
                const auto startedMaybe = index == 0
                                              ? expected<void, string>( unexpected( "bindings are counted from 1"s ) )
                                              : world.Get<PlayerSettings>().TryStartRebind( action, index - 1 );
                if ( not startedMaybe )
                    throw LuaError( "settings.rebind: " + startedMaybe.error() );
            };
            settings["rebinding"] = [&world]() { return world.Get<PlayerSettings>().Rebinding(); };
            settings["reset_bindings"] = [&world]() { world.Get<PlayerSettings>().ResetBindings(); };
            lua.Globals()["settings"] = settings;
        },
        "declare settings: {\n"
        "    get: (name: string) -> boolean | number | string,\n"
        "    set: (name: string, value: boolean | number | string) -> (),\n"
        "    choices: (name: string) -> { string },\n"
        "    reset: () -> (),\n"
        "    bindings: (action: string) -> { { device: string, input: string, scale: number, rebindable: boolean } },\n"
        "    rebind: (action: string, index: number) -> (),\n"
        "    rebinding: () -> boolean,\n"
        "    reset_bindings: () -> (),\n"
        "}\n" );
}
}

ModuleType PlayerSettingsModule( Ref<PlayerSettings> settings, AudioDevice& audio )
{
    return ModuleType{
        .mName = "player_settings",
        .mDescribe = []( Reflection&, ComponentTypes& ) {},
        .mCreate = [settings = std::move( settings ), &audio]( World& world ) -> Scope<Module> {
            return CreateScope<SettingsInWorld>( world, settings, audio );
        },
        .mScripts = [&audio]( ScriptApi& api ) { ScriptsOfSettings( api, audio ); },
    };
}
}
