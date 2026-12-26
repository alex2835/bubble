#include "bubble/core/asset_path.hpp"
#include "bubble/scripts/script_runtime.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"

// The runtime's construction, the globals scripts see, and aliases.
//
// Script code can create and destroy instances while it runs, so nothing
// in the runtime keeps a reference to an entry across a call into Luau:
// before the call the handle is looked up, after it the handle is looked
// up again.
namespace bubble
{
ScriptRuntime::CurrentScope::CurrentScope( ScriptRuntime& runtime, ScriptInstanceHandle instanceHandle )
    : mRuntime( runtime ),
      mPreviousHandle( runtime.mCurrentHandle )
{
    mRuntime.mCurrentHandle = instanceHandle;
}

ScriptRuntime::CurrentScope::~CurrentScope()
{
    mRuntime.mCurrentHandle = mPreviousHandle;
}

ScriptRuntime::ScriptRuntime( LuaState& lua, AssetRegistry& assets, vector<string> callbacks )
    : mLua( lua ),
      mAssets( assets ),
      mCallbacks( std::move( callbacks ) )
{
    if ( lua.Sealed() )
        throw logic_error( "ScriptRuntime adds globals: build it before the state is sealed" );
    mPathOf = mLua.NewWeakKeyTable();
    mPropsOf = mLua.NewWeakKeyTable();
    mLocalsOf = mLua.NewWeakKeyTable();
    mSyncedOf = mLua.NewWeakKeyTable();
    mOwnedOf = mLua.NewWeakKeyTable();
    mLibraryOf = mLua.NewWeakKeyTable();
    mRequiresOf = mLua.NewWeakKeyTable();

    mOpenEnvironment = mLua.NewTable();
    mOpenEnvironment["__index"] = mLua.Globals();
    mOpenEnvironment.Freeze();
    mStrictEnvironment = mLua.NewTable();
    mStrictEnvironment["__index"] = mLua.Globals();
    mStrictEnvironment["__newindex"] = []( const LuaValue&, const LuaValue& key ) {
        throw LuaError( format( "assignment to undeclared global '{}': declare it at the top of the file, "
                                "or keep it in self",
                                key.TryAs<string>().value_or( key.Describe() ) ) );
    };
    mStrictEnvironment.Freeze();

    RegisterGlobals();
    mListenerHandle = mAssets.OnChanged( [this]( const AssetEntryBase& entry ) { Changed( entry ); } );
}

ScriptRuntime::~ScriptRuntime()
{
    mAssets.RemoveListener( mListenerHandle );
}

void ScriptRuntime::RegisterGlobals()
{
    LuaTable globals = mLua.Globals();

    globals["props"] = [this]( const LuaTable& props ) {
        const LuaTable file = mLua.CallerEnvironment();
        if ( mLibraryOf[file].Truthy() )
            throw LuaError( "props belong to entity scripts; a library shares through what it returns" );
        if ( not mPropsOf[file].IsNil() )
            throw LuaError( "props is declared once, at the top of the file" );
        mPropsOf[file] = props;
        // For its type: `type Self = typeof( P ) & { entity: entity }`.
        return props;
    };

    const auto state = [&]( const char* name, LuaTable& tables ) {
        globals[name] = [this, name, &tables]( const LuaTable& declared ) {
            const LuaTable file = mLua.CallerEnvironment();
            if ( mLibraryOf[file].Truthy() )
                throw LuaError( format( "{} belong to entity scripts; a library keeps its state in its own locals",
                                        name == "locals"sv ? "locals"s : format( "{} values", name ) ) );
            if ( not tables[file].IsNil() )
                throw LuaError( format( "{} is declared once, at the top of the file", name ) );
            tables[file] = declared;
            return declared;
        };
    };
    state( "locals", mLocalsOf );
    state( "synced", mSyncedOf );
    state( "owned", mOwnedOf );

    // The hints are for the inspector and are read on import; at run time
    // a prop is its default.
    globals["prop"] = []( const LuaValue& value, const LuaValue& hints ) {
        if ( not hints.IsNil() and not hints.Is( LuaKind::Table ) )
            throw LuaError( "prop( default, hints ): the hints are a table" );
        return value;
    };

    globals["require"] = [this]( const string& request ) {
        auto valueMaybe = TryRequire( mLua.CallerEnvironment(), request );
        if ( not valueMaybe )
            throw LuaError( valueMaybe.error() );
        return *valueMaybe;
    };

    globals["start"] = [this]( const LuaFunction& fn, const LuaRest& args ) { Start( Current( "start" ), fn, args ); };

    globals["wait"] = [this]( opt<f64> secondsMaybe ) {
        if ( not mLua.Yieldable() )
            throw LuaError( "wait works inside start( fn ), not in a callback" );
        // NaN would never be over, and waiting for ever is wait_until's job.
        if ( secondsMaybe and not isfinite( *secondsMaybe ) )
            throw LuaError( format( "wait takes a number of seconds, got {}",
                                    isnan( *secondsMaybe ) ? "nan"s : format( "{}", *secondsMaybe ) ) );
        return LuaYield{ mLua.Value( secondsMaybe.value_or( 0.0 ) ) };
    };

    globals["wait_until"] = [this]( const LuaFunction& condition ) {
        if ( not mLua.Yieldable() )
            throw LuaError( "wait_until works inside start( fn ), not in a callback" );
        return LuaYield{ condition };
    };

    // Yields a table TickInstance reads: how long, how much of it has gone,
    // what hears it, the ease.
    globals["tween"] = [this]( f64 seconds, const LuaFunction& step, opt<string> easeMaybe ) {
        if ( not mLua.Yieldable() )
            throw LuaError( "tween works inside start( fn ), not in a callback" );
        if ( not isfinite( seconds ) )
            throw LuaError( "tween takes a number of seconds" );
        const string ease = easeMaybe.value_or( "in_out" );
        if ( not TryEase( ease, 0.0 ) )
            throw LuaError( format( "tween: no ease {} (linear, in, out, in_out, back)", ease ) );
        LuaTable tween = mLua.NewTable();
        tween["seconds"] = seconds;
        tween["gone"] = 0.0;
        tween["step"] = step;
        tween["ease"] = ease;
        return LuaYield{ tween };
    };

    globals["on"] = [this]( const string& event, const LuaFunction& fn ) { Subscribe( event, fn ); };

    globals["emit"] = [this]( const string& event, const LuaRest& args ) { EmitWith( event, args ); };
}

void ScriptRuntime::Subscribe( const string& event, const LuaFunction& fn )
{
    const ScriptInstanceHandle instanceHandle = Current( "on" );
    mEvents[event].push_back( Subscriber{ instanceHandle, fn } );
    mInstances.TryGet( instanceHandle )->mEvents.insert( event );
}

ScriptInstanceHandle ScriptRuntime::Current( const char* what ) const
{
    if ( not mInstances.Alive( mCurrentHandle ) )
        throw LuaError( format( "{} works in an entity's callbacks, not at the top of a file", what ) );
    return mCurrentHandle;
}

expected<void, string> ScriptRuntime::TrySetAlias( string_view name, string_view directory )
{
    const bool named = not name.empty() and ranges::all_of( name, []( char c ) {
        return ( c >= 'a' and c <= 'z' ) or ( c >= '0' and c <= '9' ) or c == '_' or c == '-';
    } );
    if ( not named )
        return unexpected( format( "alias '{}': lowercase letters, digits, _ and - only", name ) );
    string path;
    if ( not directory.empty() )
    {
        auto validMaybe = AssetPath::TryFrom( directory );
        if ( not validMaybe )
            return unexpected( format( "alias @{}: {}", name, validMaybe.error() ) );
        path = validMaybe->String();
    }
    mAliases[string( name )] = std::move( path );
    return {};
}
}
