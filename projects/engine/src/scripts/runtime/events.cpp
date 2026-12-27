#include "bubble/core/profile.hpp"
#include "bubble/scripts/script_runtime.hpp"

// Events between instances: on( event, fn ) and emit( event, ... ).
namespace bubble
{
void ScriptRuntime::EmitWith( string_view event, const LuaRest& args )
{
    const auto found = mEvents.find( event );
    if ( found == mEvents.end() )
        return;
    // A copy: subscribing or leaving during the calls changes the list,
    // not this pass over it.
    const vector<Subscriber> subscribers = found->second;
    for ( const Subscriber& subscriber : subscribers )
    {
        if ( not Listens( subscriber.mInstanceHandle ) )
            continue;
        expected<LuaValue, ScriptError> calledMaybe;
        {
            BUBBLE_PROFILE_ZONE_TEXT(
                mScripts.TryGet( mInstances.TryGet( subscriber.mInstanceHandle )->mScriptHandle )->mPath );
            const CurrentScope scope( *this, subscriber.mInstanceHandle );
            calledMaybe = subscriber.mFunction( Self( subscriber.mInstanceHandle ), args );
        }
        if ( not calledMaybe )
            Fail( subscriber.mInstanceHandle, calledMaybe.error() );
    }
}
}
