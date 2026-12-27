#include "bubble/editor/agent_play.hpp"
#include "bubble/core/log.hpp"
#include "bubble/data/value_json.hpp"
#include "bubble/editor/editor_project.hpp"
#include "bubble/editor/play_session.hpp"
#include "bubble/reflection/field_path.hpp"
#include "bubble/render/gpu/gpu.hpp"
#include "bubble/render/gpu/renderer.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/ui/ui.hpp"
#include "bubble/world/game.hpp"
#include "bubble/world/transform.hpp"

namespace bubble
{
namespace
{
constexpr f64 cFrame = 1.0 / 60.0;
constexpr f64 cLongest = 60.0;
constexpr size_t cMostSamples = 200;
constexpr size_t cMostPictures = 8;
constexpr size_t cMostSaid = 60;
// Of real time, the way back to a moment with it: McpServer answers for a
// call after 60 s, done or not.
constexpr auto cPatience = chrono::seconds( 40 );
// For files the game asked for.
constexpr auto cLoads = chrono::seconds( 10 );
// The pad an action bound to one alone is held on.
constexpr u32 cGamepad = 0xA6E27;

i64 FrameAt( f64 seconds )
{
    return static_cast<i64>( round( seconds / cFrame ) );
}

unexpected<string> Wrong( string_view where, string_view what )
{
    return unexpected( format( "{}: {}", where, what ) );
}

// ---- what is held -----------------------------------------------------------------

struct AxisHeld
{
    GamepadAxis mAxis = GamepadAxis::LeftX;
    f32 mValue = 0;
    friend bool operator==( const AxisHeld&, const AxisHeld& ) = default;
};
using Control = variant<Key, MouseButton, GamepadButton, AxisHeld>;

// An input as the devices do it, in frames.
struct Doing
{
    i64 mFrom = 0;
    // The first it is over in.
    i64 mUntil = 0;
    opt<Control> mControlMaybe;
    // Each frame's.
    vec2 mMoved{ 0.0f };
    f32 mWheel = 0;
    opt<PlayInput::Click> mClickMaybe;
    string mTyped;
    string mWhere;
};

// How a player would do `hold` with the bindings there are.
expected<void, string> TryBind( const PlayInput::Hold& hold, const ActionMap& map, f32 sensitivity, Doing& doing )
{
    const auto nameMaybe = Name::TryFrom( hold.mAction );
    const auto indexMaybe = nameMaybe ? map.TryIndexOf( *nameMaybe ) : nullopt;
    if ( not indexMaybe )
        return unexpected( format( "no action {} (actions: {})", hold.mAction, map.Names() ) );
    if ( hold.mValue == 0 )
        return unexpected( "value: 0 does nothing"s );
    const vector<ActionBinding>& bindings = map.List()[*indexMaybe].mBindings;
    // The binding pushed so far that the action is `value`.
    const auto pushOf = [&]( const ActionBinding& binding ) { return hold.mValue / binding.mScale; };
    const bool whole = abs( hold.mValue ) >= 1.0f;
    // Down or up: only a whole value, on its own side.
    for ( const ActionBinding& binding : bindings )
    {
        if ( not whole or pushOf( binding ) < 0 )
            continue;
        if ( const auto* key = get_if<Key>( &binding.mInput ) )
            doing.mControlMaybe = *key;
        else if ( const auto* button = get_if<MouseButton>( &binding.mInput ) )
            doing.mControlMaybe = *button;
        if ( doing.mControlMaybe )
            return {};
    }
    for ( const ActionBinding& binding : bindings )
        if ( const auto* axis = get_if<MouseAxis>( &binding.mInput ) )
        {
            const f32 each = pushOf( binding ) / static_cast<f32>( doing.mUntil - doing.mFrom );
            if ( *axis == MouseAxis::Wheel )
                doing.mWheel = each;
            else
                ( *axis == MouseAxis::X ? doing.mMoved.x : doing.mMoved.y ) = each / max( sensitivity, 1e-3f );
            return {};
        }
    for ( const ActionBinding& binding : bindings )
    {
        if ( const auto* button = get_if<GamepadButton>( &binding.mInput ); button and whole and pushOf( binding ) > 0 )
            doing.mControlMaybe = *button;
        else if ( const auto* axis = get_if<GamepadAxis>( &binding.mInput ) )
        {
            const f32 push = clamp( pushOf( binding ), -1.0f, 1.0f );
            const bool trigger = *axis == GamepadAxis::LeftTrigger or *axis == GamepadAxis::RightTrigger;
            if ( trigger and push < 0 )
                continue;
            // Past what a worn stick is forgiven.
            const f32 raw = Input::cDeadZone + abs( push ) * ( 1.0f - Input::cDeadZone );
            doing.mControlMaybe = AxisHeld{ .mAxis = *axis, .mValue = push < 0 ? -raw : raw };
        }
        if ( doing.mControlMaybe )
            return {};
    }
    return unexpected( format( "nothing {} is bound to can make it {}", hold.mAction, hold.mValue ) );
}

expected<vector<Doing>, string> TryDoings( const PlayOrder& order, const ActionMap& map, f32 sensitivity )
{
    vector<Doing> doings;
    for ( size_t at = 0; at < order.mInputs.size(); ++at )
    {
        const PlayInput& input = order.mInputs[at];
        const string where = format( "input[{}]", at );
        if ( input.mAt >= order.mSeconds )
            return Wrong( where, format( "at {} is past the end, {} s", input.mAt, order.mSeconds ) );
        Doing doing;
        doing.mFrom = FrameAt( input.mAt );
        doing.mWhere = where;
        doing.mUntil = max( doing.mFrom + 1, FrameAt( input.mAt + input.mFor ) );
        if ( const auto* hold = get_if<PlayInput::Hold>( &input.mWhat ) )
        {
            if ( const auto boundMaybe = TryBind( *hold, map, sensitivity, doing ); not boundMaybe )
                return Wrong( where, boundMaybe.error() );
        }
        else if ( const auto* press = get_if<PlayInput::Press>( &input.mWhat ) )
            doing.mControlMaybe = press->mKey;
        else if ( const auto* click = get_if<PlayInput::Click>( &input.mWhat ) )
        {
            doing.mClickMaybe = *click;
            doing.mUntil = doing.mFrom + 2;
        }
        else
            doing.mTyped = get<PlayInput::Type>( input.mWhat ).mText;
        doings.push_back( std::move( doing ) );
    }
    return doings;
}

// A player's hands: what they hold now, and where their pointer is.
class Hands
{
public:
    Hands( PlaySession& session, vector<Doing> doings ) : mSession( session ), mDoings( std::move( doings ) ) {}
    ~Hands() { LetGo(); }
    Hands( const Hands& ) = delete;
    Hands& operator=( const Hands& ) = delete;

    // What they do as `frame` begins; the error says what could not be done.
    expected<void, string> TryDo( i64 frame )
    {
        vector<Control> wanted;
        vec2 moved( 0.0f );
        f32 wheel = 0;
        for ( const Doing& doing : mDoings )
        {
            if ( frame < doing.mFrom or frame >= doing.mUntil )
                continue;
            if ( doing.mControlMaybe and not ranges::contains( wanted, *doing.mControlMaybe ) )
                wanted.push_back( *doing.mControlMaybe );
            moved += doing.mMoved;
            wheel += doing.mWheel;
        }
        // Up before down, so that one pressed again is a press.
        for ( const Control& control : vector<Control>( mHeld ) )
            if ( not ranges::contains( wanted, control ) )
                Put( control, false );
        for ( const Control& control : wanted )
            if ( not ranges::contains( mHeld, control ) )
                Put( control, true );
        if ( moved != vec2( 0.0f ) )
            mSession.Handle( MouseMove{ .mPosition = mPointer, .mDelta = moved } );
        if ( wheel != 0 )
            mSession.Handle( MouseWheel{ .mDelta = vec2( 0.0f, wheel ) } );
        for ( const Doing& doing : mDoings )
        {
            if ( doing.mClickMaybe )
            {
                if ( frame == doing.mFrom )
                {
                    if ( const auto pressedMaybe = TryPoint( doing.mClickMaybe->mPlace ); not pressedMaybe )
                        return Wrong( doing.mWhere, pressedMaybe.error() );
                    mSession.Handle( MouseDown{ .mButton = MouseButton::Left, .mPosition = mPointer } );
                    mClicking = true;
                }
                else if ( frame == doing.mUntil )
                    EndClick();
            }
            if ( frame == doing.mFrom and not doing.mTyped.empty() )
            {
                if ( not mSession.GetWorld().Get<UiWorld>().TakesText() )
                    return Wrong( doing.mWhere, "type: no ui_input has the focus: click one first" );
                mSession.Handle( TextInput{ .mText = doing.mTyped } );
            }
        }
        return {};
    }

    void LetGo()
    {
        for ( const Control& control : vector<Control>( mHeld ) )
            Put( control, false );
        if ( mGamepad )
            mSession.Handle( GamepadRemoved{ .mGamepad = cGamepad } );
        mGamepad = false;
        EndClick();
        mSession.Release();
    }

private:
    // Where it began: let go elsewhere it is no click.
    void EndClick()
    {
        if ( mClicking )
            mSession.Handle( MouseUp{ .mButton = MouseButton::Left, .mPosition = mPointer } );
        mClicking = false;
    }

    void Put( const Control& control, bool down )
    {
        if ( down )
            mHeld.push_back( control );
        else
            erase( mHeld, control );
        if ( const auto* key = get_if<Key>( &control ) )
            mSession.Handle( down ? InputEvent( KeyDown{ .mKey = *key } ) : InputEvent( KeyUp{ .mKey = *key } ) );
        else if ( const auto* button = get_if<MouseButton>( &control ) )
            mSession.Handle( down ? InputEvent( MouseDown{ .mButton = *button, .mPosition = mPointer } )
                                  : InputEvent( MouseUp{ .mButton = *button, .mPosition = mPointer } ) );
        else
        {
            if ( not mGamepad )
                mSession.Handle( GamepadAdded{ .mGamepad = cGamepad } );
            mGamepad = true;
            if ( const auto* pad = get_if<GamepadButton>( &control ) )
                mSession.Handle( down ? InputEvent( GamepadButtonDown{ .mGamepad = cGamepad, .mButton = *pad } )
                                      : InputEvent( GamepadButtonUp{ .mGamepad = cGamepad, .mButton = *pad } ) );
            else
            {
                const AxisHeld& axis = get<AxisHeld>( control );
                mSession.Handle(
                    GamepadAxisMove{ .mGamepad = cGamepad, .mAxis = axis.mAxis, .mValue = down ? axis.mValue : 0.0f } );
            }
        }
    }

    // The pointer brought to an element's middle, or to a place.
    expected<void, string> TryPoint( const variant<string, vec2>& place )
    {
        World& world = mSession.GetWorld();
        if ( world.Get<Game>().CursorLocked() )
            return unexpected( "click: the game holds the cursor, so its UI hears no mouse now"s );
        const vec2 screen = mSession.ScreenSize();
        vec2 at( 0.0f );
        if ( const auto* share = get_if<vec2>( &place ) )
            at = *share * screen;
        else
        {
            const string& path = get<string>( place );
            const auto textMaybe = Text::TryFrom( path );
            const auto entityMaybe = textMaybe ? TryResolve( world.GetScene(), EntityPath{ *textMaybe } )
                                               : expected<Entity, string>( unexpected( textMaybe.error() ) );
            if ( not entityMaybe )
                return unexpected( format( "click: {}", entityMaybe.error() ) );
            const auto boxMaybe = world.Get<UiWorld>().TryBox( *entityMaybe );
            if ( not boxMaybe )
                return unexpected( format( "click: {} is not on the screen now", path ) );
            const UiCanvasView& canvas = world.Get<UiScene>().mCanvases.at( boxMaybe->mCanvas );
            if ( canvas.mWorld )
                return unexpected( format( "click: {} is on a canvas in the world, which takes no mouse", path ) );
            at = ( boxMaybe->mMin + boxMaybe->mMax ) * 0.5f * screen.y / canvas.mSize.y;
        }
        mSession.Handle( MouseMove{ .mPosition = at, .mDelta = vec2( 0.0f ) } );
        mPointer = at;
        return {};
    }

    PlaySession& mSession;
    vector<Doing> mDoings;
    vector<Control> mHeld;
    vec2 mPointer = mSession.ScreenSize() * 0.5f;
    bool mGamepad = false;
    bool mClicking = false;
};

// ---- what is watched --------------------------------------------------------------

struct Watched
{
    string mText;
    EntityPath mEntity;
    // One of these.
    bool mWorldPosition = false;
    opt<vector<string>> mSelfMaybe;
    Name mComponent;
    opt<FieldPath> mFieldMaybe;
};

string Number( f64 value )
{
    string text = format( "{:.3f}", value );
    text.erase( text.find_last_not_of( '0' ) + 1 );
    if ( text.ends_with( '.' ) )
        text.pop_back();
    return text == "-0" ? "0"s : text;
}

string Short( vec3 value )
{
    return format( "[{}, {}, {}]", Number( value.x ), Number( value.y ), Number( value.z ) );
}

// On one line, its numbers to a thousandth.
string Short( const Json& json )
{
    if ( const auto numberMaybe = json.TryAs<f64>() )
        return Number( *numberMaybe );
    string text;
    if ( const auto arrayMaybe = json.TryAs<Json::Array>() )
    {
        for ( const Json& each : *arrayMaybe )
            text += ( text.empty() ? "" : ", " ) + Short( each );
        return "[" + text + "]";
    }
    if ( const auto objectMaybe = json.TryAs<Json::Object>() )
    {
        for ( const Json::Member& member : *objectMaybe )
            text += ( text.empty() ? "" : ", " ) + member.mKey + ": " + Short( member.mValue );
        return "{ " + text + " }";
    }
    return json.Write();
}

expected<Watched, string> TryWatched( const string& text, const ComponentTypes& types )
{
    // An entity's name may have spaces in it, a field none.
    const size_t space = text.rfind( ' ' );
    if ( space == string::npos or space == 0 or space + 1 == text.size() or not text.starts_with( '/' ) )
        return Wrong( "watch", format( "\"{}\": an entity's path, a space and what of it expected, as "
                                       "\"/player transform.position\", \"/player world_position\" or "
                                       "\"/player self.health\"",
                                       text ) );
    const auto pathMaybe = Text::TryFrom( text.substr( 0, space ) );
    if ( not pathMaybe )
        return Wrong( "watch", pathMaybe.error() );
    Watched watched{
        .mText = text, .mEntity = EntityPath{ *pathMaybe }, .mSelfMaybe = {}, .mComponent = {}, .mFieldMaybe = {}
    };
    const string what = text.substr( space + 1 );
    if ( what == "world_position" )
    {
        watched.mWorldPosition = true;
        return watched;
    }
    if ( what == "self" or what.starts_with( "self." ) )
    {
        vector<string> keys;
        for ( size_t from = what.find( '.' ); from != string::npos; )
        {
            const size_t next = what.find( '.', from + 1 );
            keys.push_back( what.substr( from + 1, next == string::npos ? next : next - from - 1 ) );
            from = next;
        }
        watched.mSelfMaybe = std::move( keys );
        return watched;
    }
    const size_t dot = what.find( '.' );
    const string component = what.substr( 0, dot );
    const auto nameMaybe = Name::TryFrom( component );
    if ( not nameMaybe or not types.TryFind( *nameMaybe ) )
        return Wrong( "watch",
                      format( "\"{}\": {} is no component (components: {})", text, component, types.Names() ) );
    if ( dot == string::npos )
        return Wrong( "watch", format( "\"{}\": which field of {}, as {}.position", text, component, component ) );
    auto fieldMaybe = FieldPath::TryParse( what.substr( dot + 1 ) );
    if ( not fieldMaybe )
        return Wrong( "watch", format( "\"{}\": {}", text, fieldMaybe.error() ) );
    watched.mComponent = *nameMaybe;
    watched.mFieldMaybe = std::move( *fieldMaybe );
    return watched;
}

// What it is now, or why there is nothing: the entity gone, no such field.
expected<string, string> TryRead( const Watched& watched, World& world, const AssetCatalog& assets )
{
    const Scene& scene = world.GetScene();
    const auto entityMaybe = TryResolve( scene, watched.mEntity );
    if ( not entityMaybe )
        return "gone"s;
    if ( watched.mWorldPosition )
        return Short( vec3( ComputeWorldMatrix( scene, *entityMaybe )[3] ) );
    if ( watched.mSelfMaybe )
        return TryLiveSelf( world, *entityMaybe, *watched.mSelfMaybe );
    const ComponentTypes& types = world.GetApp().GetComponentTypes();
    const MetaAny owner = types.TryFind( watched.mComponent )->mGet( scene, *entityMaybe );
    if ( not owner )
        return unexpected( format( "no {}", watched.mComponent.ToString() ) );
    const Reflection& reflection = types.GetReflection();
    const auto fieldMaybe = reflection.TryGetField( owner, *watched.mFieldMaybe );
    if ( not fieldMaybe )
        return unexpected( fieldMaybe.error() );
    const auto typeMaybe = reflection.TryValueTypeOf( fieldMaybe->type() );
    if ( not typeMaybe )
        return unexpected( typeMaybe.error() );
    const auto valueMaybe = reflection.TryToValue( *fieldMaybe );
    if ( not valueMaybe )
        return unexpected( valueMaybe.error() );
    const auto jsonMaybe = TryValueToJson( *valueMaybe, *typeMaybe, "value", assets );
    if ( not jsonMaybe )
        return unexpected( jsonMaybe.error() );
    return Short( *jsonMaybe );
}

// ---- the run -------------------------------------------------------------------------

// What the game asked for read in, so that a step finds it as it would the
// next time.
void AwaitLoads( EditorProject& project )
{
    Jobs& jobs = project.GetApp().GetJobs();
    const auto since = chrono::steady_clock::now();
    jobs.RunMainQueue();
    while ( project.GetAssets().LoadingCount() > 0 and chrono::steady_clock::now() - since < cLoads )
    {
        this_thread::sleep_for( chrono::milliseconds( 1 ) );
        jobs.RunMainQueue();
    }
}

// Through the eye beside an entity; nothing once it is gone.
expected<RenderCamera, string> TryCamera( const PlayEye& eye, const Scene& scene )
{
    const auto textMaybe = Text::TryFrom( eye.mEntity );
    const auto entityMaybe = textMaybe ? TryResolve( scene, EntityPath{ *textMaybe } )
                                       : expected<Entity, string>( unexpected( textMaybe.error() ) );
    if ( not entityMaybe )
        return Wrong( "view", entityMaybe.error() );
    const vec3 stands( ComputeWorldMatrix( scene, *entityMaybe )[3] );
    const vec3 way = eye.mTo - eye.mFrom;
    // Straight down or up, any way is up but that one.
    const vec3 up = abs( way.x ) + abs( way.z ) < 1e-3f * abs( way.y ) ? vec3( 0, 0, -1 ) : vec3( 0, 1, 0 );
    return RenderCamera{ .mWorld = glm::inverse( glm::lookAt( stands + eye.mFrom, stands + eye.mTo, up ) ) };
}

void Listen( u64& next, f64 at, vector<PlayReport::Said>& said )
{
    vector<LogEntry> entries;
    next = LogReadSince( next, entries );
    for ( LogEntry& entry : entries )
        if ( not said.empty() and said.back().mText == entry.mText and said.back().mLevel == entry.mLevel )
            ++said.back().mTimes;
        else
            said.push_back( PlayReport::Said{ .mAt = at, .mLevel = entry.mLevel, .mText = std::move( entry.mText ) } );
}

// Which scene a game begun now is of.
string ShownScene( const EditorProject& project )
{
    const auto shownMaybe = project.GetWorkspace().TryShownScene();
    const auto pathMaybe = shownMaybe ? shownMaybe->TryPath() : nullopt;
    return pathMaybe ? pathMaybe->String() : "a level not saved yet"s;
}
}

expected<void, string> AgentPlayer::TryBegin( const PlayOrder& order, chrono::steady_clock::time_point since )
{
    const auto run = [&]( string_view id ) {
        return mProject.GetOperators().TryRun( mProject.GetWorkspace(), id, Json() );
    };
    const auto kept = ranges::find( mKept, order.mFrom, &Kept::mName );
    if ( not order.mFrom.empty() and kept == mKept.end() )
    {
        string names;
        for ( const Kept& each : mKept )
            names += ( names.empty() ? "" : ", " ) + each.mName;
        return Wrong( "from", format( "no moment is kept as {} ({})", order.mFrom,
                                      names.empty() ? "none is" : "there are: " + names ) );
    }
    if ( ( order.mRestart or not order.mFrom.empty() ) and mProject.TryPlaying() )
        if ( auto stoppedMaybe = run( "play.stop" ); not stoppedMaybe )
            return stoppedMaybe;
    if ( not mProject.TryPlaying() )
    {
        const string scene = ShownScene( mProject );
        if ( not order.mFrom.empty() and kept->mScene != scene )
            return Wrong( "from", format( "{} is of {}, and {} is shown", order.mFrom, kept->mScene, scene ) );
        if ( auto startedMaybe = run( "play.start" ); not startedMaybe )
            return startedMaybe;
        mPast.clear();
        mScene = scene;
        mToken = mProject.TryPlaying()->Token();
    }
    PlaySession& session = *mProject.TryPlaying();
    session.SetHeld( true );
    if ( session.Token() != mToken )
    {
        // Begun by the menu or an operator, in this very frame perhaps.
        mPast.clear();
        mScene = session.Title();
        mToken = session.Token();
    }
    AwaitLoads( mProject );
    if ( order.mFrom.empty() )
        return {};
    auto backMaybe = TryReplay( *kept, since );
    // Left halfway it is nobody's moment.
    if ( not backMaybe )
        (void)run( "play.stop" );
    return backMaybe;
}

expected<void, string> AgentPlayer::TryReplay( const Kept& kept, chrono::steady_clock::time_point since )
{
    PlaySession& session = *mProject.TryPlaying();
    const f32 sensitivity = mProject.GetPlayerSettings().Number( "mouse_sensitivity" );
    for ( const Past& past : kept.mPast )
    {
        PlayOrder order;
        order.mInputs = past.mInputs;
        order.mSeconds = past.mSeconds;
        auto doingsMaybe = TryDoings( order, mProject.GetPlayerSettings().GetActions(), sensitivity );
        if ( not doingsMaybe )
            return Wrong( "from", doingsMaybe.error() );
        session.SetScreen( vec2( 0.0f ), past.mScreen );
        Hands hands( session, std::move( *doingsMaybe ) );
        for ( i64 frame = 0; frame < past.mFrames; ++frame )
        {
            AwaitLoads( mProject );
            session.LoadAskedLevel();
            if ( const auto doneMaybe = hands.TryDo( frame ); not doneMaybe )
                return Wrong( "from", format( "on the way back to {}, {}", kept.mName, doneMaybe.error() ) );
            session.Frame( cFrame );
            if ( chrono::steady_clock::now() - since > cPatience )
                return Wrong( "from", format( "{} is too far from the game's beginning to play up to it in {} s",
                                              kept.mName, cPatience.count() ) );
        }
    }
    mPast = kept.mPast;
    return {};
}

expected<PlayReport, string> AgentPlayer::TryPlay( const PlayOrder& order, const TakePlayPicture& picture )
{
    if ( not( order.mSeconds > 0 and order.mSeconds <= cLongest ) )
        return Wrong( "seconds", format( "{}: more than 0, at most {}", order.mSeconds, cLongest ) );
    if ( order.mPictures.size() > cMostPictures )
        return Wrong( "pictures", format( "{} of them: at most {}", order.mPictures.size(), cMostPictures ) );
    vector<Watched> watched;
    for ( const string& text : order.mWatch )
    {
        auto watchedMaybe = TryWatched( text, mProject.GetApp().GetComponentTypes() );
        if ( not watchedMaybe )
            return unexpected( std::move( watchedMaybe.error() ) );
        watched.push_back( std::move( *watchedMaybe ) );
    }
    const auto since = chrono::steady_clock::now();
    // From here on what is logged is the game's.
    vector<LogEntry> before;
    u64 next = LogReadSince( ~u64{ 0 }, before );
    // A script or a model saved a moment ago is what is played.
    mProject.Refresh();
    const f32 sensitivity = mProject.GetPlayerSettings().Number( "mouse_sensitivity" );
    auto doingsMaybe = TryDoings(
        order, mProject.TryPlaying() ? mProject.GetPlayerSettings().GetActions() : mProject.GetSettings().mActions,
        sensitivity );
    if ( not doingsMaybe )
        return unexpected( std::move( doingsMaybe.error() ) );
    if ( auto begunMaybe = TryBegin( order, since ); not begunMaybe )
        return unexpected( std::move( begunMaybe.error() ) );
    PlaySession& session = *mProject.TryPlaying();
    if ( not order.mKeep.empty() and session.PlayedByHand() )
        return Wrong( "keep", "this game ran by itself or was played by hand for a while, so it cannot be played over: "
                              "\"restart\" begins one that can" );
    // What was logged on the way back was told the first time.
    if ( not order.mFrom.empty() )
        next = LogReadSince( ~u64{ 0 }, before );
    // With the keys the player has, which a game begun takes.
    doingsMaybe = TryDoings( order, mProject.GetPlayerSettings().GetActions(), sensitivity );
    if ( not doingsMaybe )
        return unexpected( std::move( doingsMaybe.error() ) );

    PlayReport report;
    const i64 frames = max<i64>( FrameAt( order.mSeconds ), 1 );
    const i64 every = max( { FrameAt( order.mEveryMaybe.value_or( order.mSeconds / 10 ) ), i64{ 1 },
                             ( frames + static_cast<i64>( cMostSamples ) - 1 ) / static_cast<i64>( cMostSamples ) } );
    const auto sample = [&]( f64 at ) {
        PlayReport::Sample& taken = report.mSamples.emplace_back( PlayReport::Sample{ .mAt = at, .mValues = {} } );
        for ( const Watched& each : watched )
        {
            auto valueMaybe = TryRead( each, session.GetWorld(), mProject.GetCatalog() );
            taken.mValues.push_back( valueMaybe ? std::move( *valueMaybe ) : "- " + valueMaybe.error() );
        }
    };
    if ( not watched.empty() )
        sample( 0 );
    session.SetScreen( vec2( 0.0f ), session.ScreenSize() );
    {
        Hands hands( session, std::move( *doingsMaybe ) );
        for ( i64 frame = 0; frame < frames and report.mStopped.empty(); ++frame )
        {
            AwaitLoads( mProject );
            const f64 at = static_cast<f64>( frame + 1 ) * cFrame;
            session.LoadAskedLevel();
            if ( auto doneMaybe = hands.TryDo( frame ); not doneMaybe )
            {
                report.mStopped = std::move( doneMaybe.error() );
                break;
            }
            session.Frame( cFrame );
            report.mPlayed = at;
            Listen( next, at, report.mSaid );
            if ( not watched.empty() and ( ( frame + 1 ) % every == 0 or frame + 1 == frames ) )
                sample( at );
            for ( const f64 wanted : order.mPictures )
                if ( clamp( FrameAt( wanted ), i64{ 1 }, frames ) == frame + 1 )
                {
                    expected<Rgba8Picture, string> takenMaybe = unexpected( string() );
                    auto cameraMaybe = order.mEyeMaybe ? TryCamera( *order.mEyeMaybe, session.GetWorld().GetScene() )
                                                       : expected<RenderCamera, string>( RenderCamera{} );
                    if ( not cameraMaybe )
                        takenMaybe = unexpected( std::move( cameraMaybe.error() ) );
                    else
                        takenMaybe = picture( session.GetWorld(),
                                              order.mEyeMaybe ? opt<RenderCamera>( *cameraMaybe ) : nullopt );
                    // Bodies are posed for who looks: as if nobody had, so
                    // that a picture taken changes nothing after it.
                    session.GetWorld().Get<RenderScene>().mSeenFrom.clear();
                    report.mPictures.push_back( { .mAt = at, .mPictureMaybe = std::move( takenMaybe ) } );
                }
            if ( session.GetWorld().Get<Game>().QuitAsked() )
                report.mStopped = "the game asked to quit";
            else if ( chrono::steady_clock::now() - since > cPatience and frame + 1 < frames )
                report.mStopped =
                    format( "it took {} s of real time: play the rest in another call", cPatience.count() );
        }
    }
    report.mLevel = session.Title();
    report.mPaused = session.GetWorld().Paused();
    report.mAge = static_cast<f64>( session.GetWorld().Steps() ) * cFrame;
    mPast.push_back( Past{ .mInputs = order.mInputs,
                           .mSeconds = order.mSeconds,
                           .mFrames = FrameAt( report.mPlayed ),
                           .mScreen = session.ScreenSize() } );
    if ( not order.mKeep.empty() )
    {
        erase_if( mKept, [&]( const Kept& kept ) { return kept.mName == order.mKeep; } );
        mKept.push_back( Kept{ .mName = order.mKeep, .mScene = mScene, .mPast = mPast } );
    }
    return report;
}

TakePlayPicture PlayPictures( EditorProject& project, Gpu& gpu, Renderer& renderer, i32 longest )
{
    struct Studio
    {
        RenderView mView;
        GpuTexture mPicture;
    };
    const auto studio = CreateRef<Studio>();
    return [&project, &gpu, &renderer, longest,
            studio]( World& world, opt<RenderCamera> eyeMaybe ) -> expected<Rgba8Picture, string> {
        const RenderScene& scene = world.Get<RenderScene>();
        if ( not eyeMaybe and scene.mCameras.empty() )
            return unexpected( "the game has no camera: \"view\" looks from beside an entity"s );
        // As the player's screen is, drawn finer than it is given.
        const vec2 screen = project.TryPlaying()->ScreenSize();
        const f32 scale = static_cast<f32>( max( longest, 1280 ) ) / max( screen.x, screen.y );
        const ivec2 size = glm::max( ivec2( glm::round( screen * scale ) ), ivec2( 1 ) );
        if ( not studio->mPicture or studio->mPicture.Size() != size )
            studio->mPicture = GpuTexture(
                gpu, GpuTextureOptions{ .mSize = size,
                                        .mMips = 1,
                                        .mFormat = WGPUTextureFormat_RGBA8UnormSrgb,
                                        .mUsage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc,
                                        .mLabel = "an agent's picture" } );
        const RenderTarget target{ .mView = studio->mPicture.View(),
                                   .mSize = size,
                                   .mFormat = studio->mPicture.Format() };
        const auto since = chrono::steady_clock::now();
        while ( true )
        {
            renderer.Draw( studio->mView, scene, eyeMaybe ? *eyeMaybe : scene.mCameras.front(), target,
                           eyeMaybe ? OptRef<const UiScene>() : OptRef<const UiScene>( world.Get<UiScene>() ) );
            if ( ( studio->mView.Stats().mLoading == 0 and project.GetAssets().LoadingCount() == 0 ) or
                 chrono::steady_clock::now() - since > cLoads )
                break;
            this_thread::sleep_for( chrono::milliseconds( 1 ) );
            gpu.Poll();
            project.GetApp().GetJobs().RunMainQueue();
        }
        auto pixelsMaybe = gpu.TryReadRgba8( studio->mPicture );
        if ( not pixelsMaybe )
            return unexpected( std::move( pixelsMaybe.error() ) );
        return ShrinkRgba8( *pixelsMaybe, size, longest );
    };
}

// ---- as JSON and as text ----------------------------------------------------------------

namespace
{
expected<f64, string> TryNumber( const Json& json, string_view where )
{
    if ( const auto numberMaybe = json.TryAs<f64>() )
        return *numberMaybe;
    return Wrong( where, format( "a number expected, got {}", json.Describe() ) );
}

expected<string, string> TryText( const Json& json, string_view where )
{
    if ( const auto textMaybe = json.TryAs<string>() )
        return *textMaybe;
    return Wrong( where, format( "a text expected, got {}", json.Describe() ) );
}

template <glm::length_t N>
expected<glm::vec<N, f32>, string> TryVector( const Json& json, string_view where )
{
    const auto arrayMaybe = json.TryAs<Json::Array>();
    if ( not arrayMaybe or arrayMaybe->size() != static_cast<size_t>( N ) )
        return Wrong( where, format( "{} numbers expected, got {}", N, json.Describe() ) );
    glm::vec<N, f32> vector( 0.0f );
    for ( glm::length_t at = 0; at < N; ++at )
    {
        const auto numberMaybe = TryNumber( ( *arrayMaybe )[static_cast<size_t>( at )], where );
        if ( not numberMaybe )
            return unexpected( numberMaybe.error() );
        vector[at] = static_cast<f32>( *numberMaybe );
    }
    return vector;
}

// Every member read by `read`, which says false for one it does not know.
expected<void, string> TryMembers( const Json& json,
                                   string_view where,
                                   string_view known,
                                   const function<expected<bool, string>( const string&, const Json& )>& read )
{
    const auto objectMaybe = json.TryAs<Json::Object>();
    if ( not objectMaybe )
        return Wrong( where, format( "an object expected, got {}", json.Describe() ) );
    for ( const Json::Member& member : *objectMaybe )
    {
        const auto knownMaybe = read( member.mKey, member.mValue );
        if ( not knownMaybe )
            return unexpected( knownMaybe.error() );
        if ( not *knownMaybe )
            return Wrong( where, format( "no {} here (there are: {})", member.mKey, known ) );
    }
    return {};
}

// A value read into `into`, or its error.
template <typename T, typename Into>
expected<bool, string> Take( expected<T, string> valueMaybe, Into& into )
{
    if ( not valueMaybe )
        return unexpected( std::move( valueMaybe.error() ) );
    into = static_cast<Into>( std::move( *valueMaybe ) );
    return true;
}

expected<PlayInput, string> TryInput( const Json& json, const string& where )
{
    PlayInput input;
    PlayInput::Hold hold;
    size_t kinds = 0;
    opt<f32> valueMaybe;
    auto readMaybe = TryMembers(
        json, where, "at, for, action, value, key, click, type",
        [&]( const string& key, const Json& value ) -> expected<bool, string> {
            const string at = format( "{}.{}", where, key );
            if ( key == "at" )
                return Take( TryNumber( value, at ), input.mAt );
            if ( key == "for" )
                return Take( TryNumber( value, at ), input.mFor );
            if ( key == "value" )
                return Take( TryNumber( value, at ).transform( []( f64 n ) { return static_cast<f32>( n ); } ),
                             valueMaybe );
            if ( key == "action" )
            {
                ++kinds;
                return Take( TryText( value, at ), hold.mAction );
            }
            if ( key == "key" )
            {
                ++kinds;
                const auto nameMaybe = TryText( value, at );
                if ( not nameMaybe )
                    return unexpected( nameMaybe.error() );
                const auto keyMaybe = TryKeyFromName( *nameMaybe );
                if ( not keyMaybe )
                    return Wrong( at, format( "no key {} (as w, space, left_shift, 1, enter)", *nameMaybe ) );
                input.mWhat = PlayInput::Press{ .mKey = *keyMaybe };
                return true;
            }
            if ( key == "click" )
            {
                ++kinds;
                if ( const auto pathMaybe = value.TryAs<string>() )
                {
                    input.mWhat = PlayInput::Click{ .mPlace = *pathMaybe };
                    return true;
                }
                const auto placeMaybe = TryVector<2>( value, at );
                if ( not placeMaybe )
                    return Wrong( at, "an element's path or [across, down] as shares of the screen expected" );
                input.mWhat = PlayInput::Click{ .mPlace = *placeMaybe };
                return true;
            }
            if ( key == "type" )
            {
                ++kinds;
                auto textMaybe = TryText( value, at );
                if ( not textMaybe )
                    return unexpected( std::move( textMaybe.error() ) );
                input.mWhat = PlayInput::Type{ .mText = std::move( *textMaybe ) };
                return true;
            }
            return false;
        } );
    if ( not readMaybe )
        return unexpected( std::move( readMaybe.error() ) );
    if ( kinds != 1 )
        return Wrong( where, "one of action, key, click and type expected" );
    if ( not( input.mAt >= 0 ) or not( input.mFor >= 0 ) )
        return Wrong( where, "at and for are not below 0" );
    if ( not hold.mAction.empty() )
    {
        hold.mValue = valueMaybe.value_or( 1.0f );
        input.mWhat = std::move( hold );
    }
    else if ( valueMaybe )
        return Wrong( where, "value is an action's" );
    return input;
}
}

expected<PlayOrder, string> TryPlayOrder( const Json& args )
{
    PlayOrder order;
    // Spread over the time once it is known.
    opt<f64> countMaybe = 1.0;
    auto readMaybe =
        TryMembers( args, "play", "restart, from, keep, seconds, input, watch, every, pictures, view, max_size",
                    [&]( const string& key, const Json& value ) -> expected<bool, string> {
                        if ( key == "restart" )
                        {
                            const auto flagMaybe = value.TryAs<bool>();
                            if ( not flagMaybe )
                                return Wrong( key, format( "true or false expected, got {}", value.Describe() ) );
                            order.mRestart = *flagMaybe;
                            return true;
                        }
                        if ( key == "from" )
                            return Take( TryText( value, key ), order.mFrom );
                        if ( key == "keep" )
                            return Take( TryText( value, key ), order.mKeep );
                        if ( key == "seconds" )
                            return Take( TryNumber( value, key ), order.mSeconds );
                        if ( key == "every" )
                            return Take( TryNumber( value, key ), order.mEveryMaybe );
                        // The tool's own.
                        if ( key == "max_size" )
                            return true;
                        if ( key == "view" )
                        {
                            PlayEye eye;
                            auto eyeMaybe =
                                TryMembers( value, key, "entity, from, to",
                                            [&]( const string& name, const Json& each ) -> expected<bool, string> {
                                                const string where = "view." + name;
                                                if ( name == "entity" )
                                                    return Take( TryText( each, where ), eye.mEntity );
                                                if ( name == "from" )
                                                    return Take( TryVector<3>( each, where ), eye.mFrom );
                                                if ( name == "to" )
                                                    return Take( TryVector<3>( each, where ), eye.mTo );
                                                return false;
                                            } );
                            if ( not eyeMaybe )
                                return unexpected( std::move( eyeMaybe.error() ) );
                            if ( eye.mEntity.empty() )
                                return Wrong( key, "entity: the path of what it stands beside expected" );
                            if ( eye.mFrom == eye.mTo )
                                return Wrong( key, "from and to are one place" );
                            order.mEyeMaybe = std::move( eye );
                            return true;
                        }
                        const auto arrayMaybe = value.TryAs<Json::Array>();
                        if ( key == "pictures" )
                        {
                            if ( not arrayMaybe )
                                return Take( TryNumber( value, key ), countMaybe );
                            countMaybe.reset();
                            for ( const Json& each : *arrayMaybe )
                            {
                                const auto atMaybe = TryNumber( each, key );
                                if ( not atMaybe )
                                    return unexpected( atMaybe.error() );
                                order.mPictures.push_back( *atMaybe );
                            }
                            return true;
                        }
                        if ( key != "input" and key != "watch" )
                            return false;
                        if ( not arrayMaybe )
                            return Wrong( key, format( "a list expected, got {}", value.Describe() ) );
                        for ( size_t at = 0; at < arrayMaybe->size(); ++at )
                        {
                            const string where = format( "{}[{}]", key, at );
                            if ( key == "input" )
                            {
                                auto inputMaybe = TryInput( ( *arrayMaybe )[at], where );
                                if ( not inputMaybe )
                                    return unexpected( std::move( inputMaybe.error() ) );
                                order.mInputs.push_back( std::move( *inputMaybe ) );
                            }
                            else
                            {
                                auto textMaybe = TryText( ( *arrayMaybe )[at], where );
                                if ( not textMaybe )
                                    return unexpected( std::move( textMaybe.error() ) );
                                order.mWatch.push_back( std::move( *textMaybe ) );
                            }
                        }
                        return true;
                    } );
    if ( not readMaybe )
        return unexpected( std::move( readMaybe.error() ) );
    if ( countMaybe )
    {
        if ( not( *countMaybe >= 0 and *countMaybe <= static_cast<f64>( cMostPictures ) ) )
            return Wrong( "pictures", format( "{}: 0 to {}, or a list of times", *countMaybe, cMostPictures ) );
        const auto count = static_cast<i64>( *countMaybe );
        for ( i64 at = 1; at <= count; ++at )
            order.mPictures.push_back( order.mSeconds * static_cast<f64>( at ) / static_cast<f64>( count ) );
    }
    return order;
}

string Describe( const PlayReport& report, const PlayOrder& order )
{
    string out =
        format( "Played {:.2f} s of {}; the game stands at {:.2f} s.\n", report.mPlayed, report.mLevel, report.mAge );
    if ( not report.mStopped.empty() )
        out += format( "Stopped early: {}\n", report.mStopped );
    if ( report.mPaused )
        out += "The game is paused - its own menu, or play.pause -: its steps do not go on.\n";
    if ( not order.mKeep.empty() )
        out += format( "Kept as {}: \"from\" goes back to it.\n", order.mKeep );
    if ( not report.mSamples.empty() )
    {
        out += "\ntime";
        for ( const string& each : order.mWatch )
            out += " | " + each;
        out += '\n';
        for ( const PlayReport::Sample& sample : report.mSamples )
        {
            out += format( "{:.2f}", sample.mAt );
            for ( const string& value : sample.mValues )
                out += " | " + value;
            out += '\n';
        }
    }
    if ( report.mSaid.empty() )
        return out + "\nNothing was logged.";
    out += "\nlog:\n";
    // The errors before the rest, when there is too much of it.
    vector<const PlayReport::Said*> told;
    for ( const bool wrong : { true, false } )
        for ( const PlayReport::Said& said : report.mSaid )
            if ( ( said.mLevel == LogLevel::Error or said.mLevel == LogLevel::Warning ) == wrong and
                 told.size() < cMostSaid )
                told.push_back( &said );
    for ( const PlayReport::Said& said : report.mSaid )
        if ( ranges::contains( told, &said ) )
            out += format( "[{:.2f}] {}{}{}\n", said.mAt,
                           said.mLevel == LogLevel::Error     ? "error: "
                           : said.mLevel == LogLevel::Warning ? "warning: "
                                                              : "",
                           said.mText, said.mTimes > 1 ? format( " (x{})", said.mTimes ) : "" );
    if ( told.size() < report.mSaid.size() )
        out += format( "... {} more: read_log has them\n", report.mSaid.size() - told.size() );
    return out;
}
}
