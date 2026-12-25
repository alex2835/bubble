#include "bubble/editor/graph_view.hpp"
#include "bubble/animation/animation.hpp"
#include "bubble/editor/editor_style.hpp"
#include "bubble/editor/panel.hpp"
#include "bubble/editor/play_session.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/matrix.hpp"
#include <imgui.h>
#include <imgui_stdlib.h>

// After ImGui's own header, which it takes as given.
#include <imgui_node_editor.h>

namespace ed = ax::NodeEditor;

namespace bubble
{
namespace
{
// The canvas's ids: a node and its two pins three apart, links far above
// any node's.
constexpr uintptr_t cLinks = uintptr_t( 1 ) << 24;

ed::NodeId NodeIdOf( u32 index )
{
    return ed::NodeId( uintptr_t( 3 ) * index + 1 );
}

ed::PinId InPinOf( u32 index )
{
    return ed::PinId( uintptr_t( 3 ) * index + 2 );
}

ed::PinId OutPinOf( u32 index )
{
    return ed::PinId( uintptr_t( 3 ) * index + 3 );
}

u32 NodeOfPin( ed::PinId pin )
{
    return static_cast<u32>( ( pin.Get() - 1 ) / 3 );
}

bool IsOutPin( ed::PinId pin )
{
    return ( pin.Get() - 1 ) % 3 == 2;
}

bool IsInPin( ed::PinId pin )
{
    return ( pin.Get() - 1 ) % 3 == 1;
}

constexpr ImVec4 cEntry = EditorColor::cSet;
constexpr ImVec4 cRefused = EditorColor::cError;

Value TextValue( string_view text )
{
    return Value( *Text::TryFrom( text ) );
}

OptRef<const Json> TryMember( const Json& json, string_view key )
{
    return json.TryAs<Json::Object>() ? json.TryFind( key ) : nullopt;
}

opt<string> TryTextAt( const Json& json, string_view key )
{
    const auto memberMaybe = TryMember( json, key );
    return memberMaybe and memberMaybe->TryAs<string>() ? opt<string>( *memberMaybe->TryAs<string>() ) : nullopt;
}

// A point the editor kept: [x, y].
opt<vec2> TryPoint( OptRef<const Json> jsonMaybe )
{
    const auto arrayMaybe = jsonMaybe ? jsonMaybe->TryAs<Json::Array>() : nullopt;
    if ( not arrayMaybe or arrayMaybe->size() != 2 or not( *arrayMaybe )[0].TryAs<f64>() or
         not( *arrayMaybe )[1].TryAs<f64>() )
        return nullopt;
    return vec2( static_cast<f32>( *( *arrayMaybe )[0].TryAs<f64>() ),
                 static_cast<f32>( *( *arrayMaybe )[1].TryAs<f64>() ) );
}

// What a state plays, in a few words.
string Summary( const Json& state )
{
    if ( const auto clipMaybe = TryTextAt( state, "clip" ); clipMaybe and not clipMaybe->empty() )
        return *clipMaybe;
    if ( const auto blendMaybe = TryMember( state, "blend" ) )
    {
        const auto pointsMaybe = TryMember( *blendMaybe, "points" );
        const size_t count =
            pointsMaybe and pointsMaybe->TryAs<Json::Array>() ? pointsMaybe->TryAs<Json::Array>()->size() : 0;
        const auto secondMaybe = TryTextAt( *blendMaybe, "param_y" );
        return format( "blend of {} on {}{}", count, TryTextAt( *blendMaybe, "param" ).value_or( "?" ),
                       secondMaybe ? format( ", {}", *secondMaybe ) : "" );
    }
    return "rest pose";
}

// What a state plays: its clip, or its blend's, each once.
vector<string> ClipsOf( const Json& state )
{
    vector<string> clips;
    if ( const auto clipMaybe = TryTextAt( state, "clip" ); clipMaybe and not clipMaybe->empty() )
        clips.push_back( *clipMaybe );
    if ( const auto blendMaybe = TryMember( state, "blend" ) )
        if ( const auto pointsMaybe = TryMember( *blendMaybe, "points" );
             pointsMaybe and pointsMaybe->TryAs<Json::Array>() )
            for ( const Json& point : *pointsMaybe->TryAs<Json::Array>() )
                if ( const auto valuesMaybe = point.TryAs<Json::Array>(); valuesMaybe and not valuesMaybe->empty() )
                    if ( const auto nameMaybe = ( *valuesMaybe )[0].TryAs<string>();
                         nameMaybe and not nameMaybe->empty() and not ranges::contains( clips, *nameMaybe ) )
                        clips.push_back( *nameMaybe );
    return clips;
}

// A clip's events as the graph keeps them, [ [time, name], ... ].
vector<pair<f64, string>> EventsOf( const Json& graph, const string& clip )
{
    vector<pair<f64, string>> events;
    const auto allMaybe = TryMember( graph, "events" );
    const auto listMaybe = allMaybe ? TryMember( *allMaybe, clip ) : nullopt;
    if ( listMaybe and listMaybe->TryAs<Json::Array>() )
        for ( const Json& event : *listMaybe->TryAs<Json::Array>() )
            if ( const auto pairMaybe = event.TryAs<Json::Array>(); pairMaybe and pairMaybe->size() == 2 and
                                                                    ( *pairMaybe )[0].TryAs<f64>() and
                                                                    ( *pairMaybe )[1].TryAs<string>() )
                events.emplace_back( *( *pairMaybe )[0].TryAs<f64>(), *( *pairMaybe )[1].TryAs<string>() );
    return events;
}

// A share as a person would write it.
f64 Thousandth( f32 share )
{
    return round( static_cast<f64>( share ) * 1000.0 ) / 1000.0;
}

vector<string> StateNames( const Json& data )
{
    vector<string> names;
    if ( const auto statesMaybe = TryMember( data, "states" ); statesMaybe and statesMaybe->TryAs<Json::Object>() )
        for ( const Json::Member& member : *statesMaybe->TryAs<Json::Object>() )
            names.push_back( member.mKey );
    return names;
}
}

OptRef<const Json> TryMachine( const Json& graph, string_view layer )
{
    if ( layer.empty() )
        return graph;
    const auto layersMaybe = TryMember( graph, "layers" );
    return layersMaybe ? TryMember( *layersMaybe, layer ) : nullopt;
}

string MachinePrefix( string_view layer )
{
    return layer.empty() ? string() : format( "layers.{}.", layer );
}

// The canvas's own state, as imgui-node-editor keeps it: made and destroyed
// with the view, its settings in the document rather than a file of its own.
struct GraphView::Canvas
{
    ed::EditorContext* mContext = nullptr;

    Canvas()
    {
        ed::Config config;
        config.SettingsFile = nullptr;
        mContext = ed::CreateEditor( &config );
        IndexOf( "*" );
        IndexOf( "return" );
    }
    ~Canvas() { ed::DestroyEditor( mContext ); }
    Canvas( const Canvas& ) = delete;
    Canvas& operator=( const Canvas& ) = delete;

    u32 IndexOf( const string& node )
    {
        const auto found = mIndices.find( node );
        if ( found != mIndices.end() )
            return found->second;
        const u32 index = static_cast<u32>( mNames.size() );
        mIndices.emplace( node, index );
        mNames.push_back( node );
        return index;
    }

    // A node's place among the canvas's ids, by its name: "*" first, then
    // "return", then each state as it was first seen.
    hmap<string, u32> mIndices;
    vector<string> mNames;
    // Where each node was put last - from the document or by the mouse -,
    // where it is drawn, and its middle on the screen.
    hmap<string, vec2> mPut;
    hmap<string, vec2> mDrawn;
    hmap<string, vec2> mOnScreen;
    u64 mShownVersion = ~u64( 0 );
    u32 mFramesShown = 0;
};

// A node as it is drawn: a state, the any state or the return.
struct GraphView::Node
{
    string mName;
    string mTitle;
    string mSummary;
    bool mIn = true;
    bool mOut = true;
    bool mEntry = false;
    opt<vec2> mPlaceMaybe;
    // Where it goes when the document keeps no place for it.
    vec2 mFallback{ 0.0f };
};

GraphView::GraphView( EditorProject& project ) : mProject( project )
{
    mCanvases.emplace( "", CreateScope<Canvas>() );
}

GraphView::~GraphView() = default;

GraphView::Canvas& GraphView::On() const
{
    return *mCanvases.at( mLayer );
}

u32 GraphView::IndexOf( const string& node )
{
    return On().IndexOf( node );
}

void GraphView::ShowLayer( string layer )
{
    mShowLayerMaybe = std::move( layer );
}

opt<vec2> GraphView::TryTabOnScreen( string_view layer ) const
{
    const auto found = mTabs.find( string( layer ) );
    return found != mTabs.end() ? opt<vec2>( found->second ) : nullopt;
}

void GraphView::Select( string node )
{
    mSelect = node;
    mSelectedState = node == "*" or node == "return" ? string() : std::move( node );
    mSelectedTransition.reset();
}

opt<vec2> GraphView::TryNodeAt( string_view node ) const
{
    const auto found = On().mDrawn.find( string( node ) );
    return found != On().mDrawn.end() ? opt<vec2>( found->second ) : nullopt;
}

opt<vec2> GraphView::TryNodeOnScreen( string_view node ) const
{
    const auto found = On().mOnScreen.find( string( node ) );
    return found != On().mOnScreen.end() ? opt<vec2>( found->second ) : nullopt;
}

void GraphView::Run( string_view op, Value::Record args )
{
    mPending.emplace_back( string( op ), std::move( args ) );
}

void GraphView::RunHere( string_view op, Value::Record args )
{
    if ( not mLayer.empty() )
        args.push_back( ValueField{ .mName = "layer"_n, .mValue = TextValue( mLayer ) } );
    Run( op, std::move( args ) );
}

void GraphView::Layers( const DataDocument& document )
{
    vector<string> layers;
    if ( const auto layersMaybe = TryMember( document.GetData(), "layers" );
         layersMaybe and layersMaybe->TryAs<Json::Object>() )
        for ( const Json::Member& member : *layersMaybe->TryAs<Json::Object>() )
            layers.push_back( member.mKey );
    // Gone from the document, or named otherwise by an undo.
    if ( mShowLayerMaybe and not mShowLayerMaybe->empty() and not ranges::contains( layers, *mShowLayerMaybe ) )
        mShowLayerMaybe.reset();
    if ( not mLayer.empty() and not ranges::contains( layers, mLayer ) )
        mShowLayerMaybe = mShowLayerMaybe.value_or( "" );

    string on = mLayer;
    mTabs.clear();
    if ( ImGui::BeginTabBar( "layers", ImGuiTabBarFlags_FittingPolicyScroll ) )
    {
        const auto tab = [&]( const string& layer, const char* title ) {
            const bool asked = mShowLayerMaybe and *mShowLayerMaybe == layer;
            const bool shown =
                ImGui::BeginTabItem( title, nullptr, asked ? ImGuiTabItemFlags_SetSelected : ImGuiTabItemFlags_None );
            const ImVec2 low = ImGui::GetItemRectMin();
            const ImVec2 high = ImGui::GetItemRectMax();
            mTabs[layer] = vec2( ( low.x + high.x ) * 0.5f, ( low.y + high.y ) * 0.5f );
            if ( shown )
            {
                // The one asked for is on in a frame: till then the tab bar
                // still has the other.
                if ( asked )
                    mShowLayerMaybe.reset();
                if ( not mShowLayerMaybe )
                    on = layer;
                ImGui::EndTabItem();
            }
        };
        tab( "", "Body" );
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip( "The graph's own states; the layers after it play over them, the last on top" );
        for ( size_t at = 0; at < layers.size(); ++at )
        {
            const string& layer = layers[at];
            ImGui::PushID( layer.c_str() );
            tab( layer, layer.c_str() );
            if ( ImGui::BeginPopupContextItem( "layer" ) )
            {
                if ( ImGui::IsWindowAppearing() )
                    mLayerName = layer;
                const auto named = [&]( string_view key, Value value ) {
                    return Value::Record{ ValueField{ .mName = "layer"_n, .mValue = TextValue( layer ) },
                                          ValueField{ .mName = Name::Declare( key ), .mValue = std::move( value ) } };
                };
                ImGui::SetNextItemWidth( ImGui::GetFontSize() * 9.0f );
                if ( ImGui::InputText( "Name", &mLayerName, ImGuiInputTextFlags_EnterReturnsTrue ) and
                     mLayerName != layer )
                {
                    Run( "graph.rename_layer", named( "name", TextValue( mLayerName ) ) );
                    mShowLayerMaybe = mLayerName;
                    ImGui::CloseCurrentPopup();
                }
                if ( ImGui::MenuItem( "Move Left", nullptr, false, at > 0 ) )
                    Run( "graph.move_layer", named( "index", Value( static_cast<f64>( at ) ) ) );
                if ( ImGui::MenuItem( "Move Right", nullptr, false, at + 1 < layers.size() ) )
                    Run( "graph.move_layer", named( "index", Value( static_cast<f64>( at + 2 ) ) ) );
                ImGui::Separator();
                if ( ImGui::MenuItem( "Delete Layer" ) )
                    Run( "graph.remove_layer",
                         Value::Record{ ValueField{ .mName = "layer"_n, .mValue = TextValue( layer ) } } );
                ImGui::EndPopup();
            }
            ImGui::PopID();
        }
        if ( ImGui::TabItemButton( "+", ImGuiTabItemFlags_Trailing | ImGuiTabItemFlags_NoTooltip ) )
        {
            // The first name free, as the operator would find: the tab to
            // show is told from it.
            string name = "layer";
            for ( int suffix = 2; ranges::contains( layers, name ); ++suffix )
                name = format( "layer_{}", suffix );
            Run( "graph.add_layer", Value::Record{ ValueField{ .mName = "name"_n, .mValue = TextValue( name ) } } );
            mAddedLayer = name;
        }
        const ImVec2 low = ImGui::GetItemRectMin();
        const ImVec2 high = ImGui::GetItemRectMax();
        mTabs["+"] = vec2( ( low.x + high.x ) * 0.5f, ( low.y + high.y ) * 0.5f );
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip( "Add a layer: states of its own that play over the body, on all of it or a part" );
        ImGui::EndTabBar();
    }
    if ( mShowLayerMaybe )
        on = *mShowLayerMaybe;
    if ( on == mLayer )
        return;
    mLayer = on;
    if ( not mCanvases.contains( mLayer ) )
        mCanvases.emplace( mLayer, CreateScope<Canvas>() );
    mSelectedState.clear();
    mSelectedTransition.reset();
    mMenuLink.reset();
}

void GraphView::Show( DataDocument& document )
{
    // In a window of its own beside the scene: turned to, its document is
    // the active one, the inspector's.
    if ( ClickedInWindow() )
        mProject.GetWorkspace().Activate( document );
    // Above the canvas: the preview beside it, or not; the layers.
    if ( ImGui::SmallButton( mPreviewShown ? "Hide Preview" : "Preview" ) )
        mPreviewShown = not mPreviewShown;
    if ( ImGui::IsItemHovered() )
        ImGui::SetTooltip( "The graph played on a model beside the canvas, its parameters set by hand" );
    Layers( document );
    Live( document );
    const Json& data = *TryMachine( document.GetData(), mLayer );
    OptRef<const Json> editorMaybe = TryMember( document.GetData(), "editor" );
    if ( editorMaybe and not mLayer.empty() )
    {
        const auto allMaybe = TryMember( *editorMaybe, "layers" );
        editorMaybe = allMaybe ? TryMember( *allMaybe, mLayer ) : nullopt;
    }
    const auto placeOf = [&]( string_view key ) {
        return editorMaybe ? TryPoint( TryMember( *editorMaybe, key ) ) : nullopt;
    };
    const vector<string> states = StateNames( data );
    const string entry = TryTextAt( data, "entry" ).value_or( states.empty() ? string() : states.front() );
    // Those no hand has placed yet stand in rows.
    constexpr size_t cInRow = 5;
    vector<Node> nodes;
    nodes.push_back( Node{ .mName = "*",
                           .mTitle = "Any state",
                           .mSummary = "tried before the state's own",
                           .mIn = false,
                           .mOut = true,
                           .mEntry = false,
                           .mPlaceMaybe = placeOf( "any" ),
                           .mFallback = vec2( -280.0f, -140.0f ) } );
    nodes.push_back( Node{ .mName = "return",
                           .mTitle = "Return",
                           .mSummary = "back to where it came from",
                           .mIn = true,
                           .mOut = false,
                           .mEntry = false,
                           .mPlaceMaybe = placeOf( "return" ),
                           .mFallback = vec2( 260.0f * static_cast<f32>( min( states.size(), cInRow ) ), 140.0f ) } );
    const OptRef<const Json> placesMaybe = editorMaybe ? TryMember( *editorMaybe, "states" ) : nullopt;
    const OptRef<const Json> statesMaybe = TryMember( data, "states" );
    for ( size_t at = 0; at < states.size(); ++at )
        nodes.push_back( Node{
            .mName = states[at],
            .mTitle = states[at],
            .mSummary = Summary( *statesMaybe->TryFind( states[at] ) ),
            .mIn = true,
            .mOut = true,
            .mEntry = states[at] == entry,
            .mPlaceMaybe = placesMaybe ? TryPoint( TryMember( *placesMaybe, states[at] ) ) : nullopt,
            .mFallback = vec2( 260.0f * static_cast<f32>( at % cInRow ), 140.0f * static_cast<f32>( at / cInRow ) ) } );

    Canvas& canvas = On();
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    ed::SetCurrentEditor( canvas.mContext );
    ed::Begin( "graph" );
    Nodes( document, nodes );
    Links( document );
    Create();
    Delete();
    Menus( document );
    // The nodes have their sizes the frame after they are first drawn: then
    // the canvas frames them all.
    if ( canvas.mFramesShown++ == 1 )
        ed::NavigateToContent( 0.0f );
    if ( not mSelect.empty() )
    {
        ed::ClearSelection();
        if ( canvas.mIndices.contains( mSelect ) )
            ed::SelectNode( NodeIdOf( IndexOf( mSelect ) ) );
        mSelect.clear();
    }
    ed::End();

    if ( not mLiveState.empty() )
        ImGui::GetWindowDrawList()->AddText( ImVec2( corner.x + 8, corner.y + 6 ),
                                             ImGui::GetColorU32( EditorColor::cLive ),
                                             format( "playing in {}", mLiveEntity ).c_str() );

    // One state or one transition selected is what the inspector shows.
    array<ed::NodeId, 2> selectedNodes{};
    array<ed::LinkId, 2> selectedLinks{};
    const int nodeCount = ed::GetSelectedNodes( selectedNodes.data(), 2 );
    const int linkCount = ed::GetSelectedLinks( selectedLinks.data(), 2 );
    mSelectedState.clear();
    mSelectedTransition.reset();
    if ( nodeCount == 1 and linkCount == 0 )
    {
        const string& name = canvas.mNames[( selectedNodes[0].Get() - 1 ) / 3];
        if ( name != "*" and name != "return" )
            mSelectedState = name;
    }
    else if ( linkCount == 1 and nodeCount == 0 )
        mSelectedTransition = selectedLinks[0].Get() - cLinks + 1;
    Moved( nodes );
    canvas.mShownVersion = document.Version();
    ed::SetCurrentEditor( nullptr );
    RunPending( document );
}

void GraphView::Nodes( const DataDocument& document, span<const Node> nodes )
{
    Canvas& canvas = On();
    const bool changed = document.Version() != canvas.mShownVersion;
    for ( const Node& node : nodes )
    {
        const u32 index = IndexOf( node.mName );
        const ed::NodeId id = NodeIdOf( index );
        const auto put = canvas.mPut.find( node.mName );
        // New to the canvas, or moved by the document - undone, placed by an
        // operator -: where the document says, or where it falls.
        if ( put == canvas.mPut.end() or ( changed and node.mPlaceMaybe and *node.mPlaceMaybe != put->second ) )
        {
            const vec2 at = node.mPlaceMaybe.value_or( node.mFallback );
            ed::SetNodePosition( id, ImVec2( at.x, at.y ) );
            canvas.mPut[node.mName] = at;
        }
        // The state the game plays now, lit.
        const bool live = node.mName == mLiveState;
        if ( live )
        {
            ed::PushStyleColor( ed::StyleColor_NodeBorder, EditorColor::cLive );
            ed::PushStyleVar( ed::StyleVar_NodeBorderWidth, 3.0f );
        }
        ed::BeginNode( id );
        ImGui::PushID( static_cast<int>( index ) );
        if ( node.mEntry )
            ImGui::TextColored( cEntry, "%s  (entry)", node.mTitle.c_str() );
        else
            ImGui::TextUnformatted( node.mTitle.c_str() );
        ImGui::TextDisabled( "%s", node.mSummary.c_str() );
        if ( node.mIn )
        {
            ed::BeginPin( InPinOf( index ), ed::PinKind::Input );
            ImGui::TextUnformatted( "> in" );
            ed::EndPin();
        }
        if ( node.mOut )
        {
            if ( node.mIn )
                ImGui::SameLine( 0.0f, ImGui::GetFontSize() * 4.0f );
            ed::BeginPin( OutPinOf( index ), ed::PinKind::Output );
            ImGui::TextUnformatted( "out >" );
            ed::EndPin();
        }
        ImGui::PopID();
        ed::EndNode();
        if ( live )
        {
            ed::PopStyleVar();
            ed::PopStyleColor();
        }
        const ImVec2 position = ed::GetNodePosition( id );
        const ImVec2 size = ed::GetNodeSize( id );
        canvas.mDrawn[node.mName] = vec2( position.x, position.y );
        const ImVec2 middle = ed::CanvasToScreen( ImVec2( position.x + size.x * 0.5f, position.y + size.y * 0.5f ) );
        canvas.mOnScreen[node.mName] = vec2( middle.x, middle.y );
    }
}

void GraphView::Links( const DataDocument& document )
{
    const Json& machine = *TryMachine( document.GetData(), mLayer );
    const auto transitionsMaybe = TryMember( machine, "transitions" );
    if ( not transitionsMaybe or not transitionsMaybe->TryAs<Json::Array>() )
        return;
    const vector<string> states = StateNames( machine );
    const auto known = [&]( const string& name ) { return ranges::contains( states, name ); };
    const Json::Array& transitions = *transitionsMaybe->TryAs<Json::Array>();
    for ( size_t at = 0; at < transitions.size(); ++at )
    {
        const auto fromMaybe = TryTextAt( transitions[at], "from" );
        const auto toMaybe = TryTextAt( transitions[at], "to" );
        // One that names no node is the document's error, which the
        // inspector shows.
        if ( not fromMaybe or not toMaybe or ( *fromMaybe != "*" and not known( *fromMaybe ) ) or
             ( *toMaybe != "return" and not known( *toMaybe ) ) )
            continue;
        const ImVec4 color = *fromMaybe == "*" ? ImVec4( 0.6f, 0.8f, 1.0f, 1.0f ) : ImVec4( 1.0f, 1.0f, 1.0f, 1.0f );
        ed::Link( ed::LinkId( cLinks + at ), OutPinOf( IndexOf( *fromMaybe ) ), InPinOf( IndexOf( *toMaybe ) ), color,
                  2.0f );
    }
}

void GraphView::Create()
{
    if ( ed::BeginCreate() )
    {
        ed::PinId start;
        ed::PinId end;
        if ( ed::QueryNewLink( &start, &end ) and start and end )
        {
            // Drawn either way, a transition goes from a right to a left.
            if ( IsInPin( start ) and IsOutPin( end ) )
            {
                const ed::PinId from = end;
                end = start;
                start = from;
            }
            const string& from = On().mNames[NodeOfPin( start )];
            const string& to = On().mNames[NodeOfPin( end )];
            if ( not IsOutPin( start ) or not IsInPin( end ) or ( from == "*" and to == "return" ) )
                ed::RejectNewItem( cRefused, 2.0f );
            else if ( ed::AcceptNewItem() )
                RunHere( "graph.add_transition",
                         Value::Record{ ValueField{ .mName = "from"_n, .mValue = TextValue( from ) },
                                        ValueField{ .mName = "to"_n, .mValue = TextValue( to ) } } );
        }
    }
    ed::EndCreate();
}

void GraphView::Delete()
{
    if ( ed::BeginDelete() )
    {
        vector<size_t> transitions;
        vector<string> states;
        ed::LinkId link;
        while ( ed::QueryDeletedLink( &link ) )
            if ( ed::AcceptDeletedItem() )
                transitions.push_back( link.Get() - cLinks );
        ed::NodeId node;
        while ( ed::QueryDeletedNode( &node ) )
        {
            const string& name = On().mNames[( node.Get() - 1 ) / 3];
            if ( name == "*" or name == "return" )
                ed::RejectDeletedItem();
            // Its transitions go with it in the document, not on the canvas.
            else if ( ed::AcceptDeletedItem( false ) )
                states.push_back( name );
        }
        // The last first: a transition taken out moves those after it.
        ranges::sort( transitions, []( size_t a, size_t b ) { return a > b; } );
        for ( const size_t at : transitions )
            RunHere( "graph.remove_transition",
                     Value::Record{ ValueField{ .mName = "index"_n, .mValue = Value( static_cast<f64>( at + 1 ) ) } } );
        for ( const string& state : states )
            RunHere( "graph.remove_state",
                     Value::Record{ ValueField{ .mName = "state"_n, .mValue = TextValue( state ) } } );
        if ( transitions.size() + states.size() > 1 )
            mPendingStep = "Delete";
    }
    ed::EndDelete();
}

void GraphView::Menus( const DataDocument& )
{
    // Inside the canvas the mouse is in its units: where a new state goes.
    const ImVec2 mouse = ImGui::GetMousePos();
    ed::Suspend();
    if ( ed::ShowBackgroundContextMenu() )
    {
        mMenuAt = vec2( mouse.x, mouse.y );
        ImGui::OpenPopup( "graph background" );
    }
    ed::NodeId node;
    if ( ed::ShowNodeContextMenu( &node ) )
    {
        mMenuNode = On().mNames[( node.Get() - 1 ) / 3];
        ImGui::OpenPopup( "graph node" );
    }
    ed::LinkId link;
    if ( ed::ShowLinkContextMenu( &link ) )
    {
        mMenuLink = link.Get() - cLinks;
        ImGui::OpenPopup( "graph link" );
    }
    if ( ImGui::BeginPopup( "graph background" ) )
    {
        if ( ImGui::MenuItem( "Add State" ) )
            RunHere( "graph.add_state",
                     Value::Record{
                         ValueField{ .mName = "x"_n, .mValue = Value( static_cast<f64>( round( mMenuAt.x ) ) ) },
                         ValueField{ .mName = "y"_n, .mValue = Value( static_cast<f64>( round( mMenuAt.y ) ) ) } } );
        ImGui::EndPopup();
    }
    if ( ImGui::BeginPopup( "graph node" ) )
    {
        const bool state = mMenuNode != "*" and mMenuNode != "return";
        if ( ImGui::MenuItem( "Make Entry", nullptr, false, state ) )
            Run( "data.set", Value::Record{ ValueField{ .mName = "path"_n,
                                                        .mValue = TextValue( MachinePrefix( mLayer ) + "entry" ) },
                                            ValueField{ .mName = "value"_n, .mValue = TextValue( mMenuNode ) } } );
        if ( ImGui::MenuItem( "Delete", "Del", false, state ) )
            RunHere( "graph.remove_state",
                     Value::Record{ ValueField{ .mName = "state"_n, .mValue = TextValue( mMenuNode ) } } );
        ImGui::EndPopup();
    }
    if ( ImGui::BeginPopup( "graph link" ) )
    {
        if ( ImGui::MenuItem( "Delete", "Del" ) and mMenuLink )
            RunHere( "graph.remove_transition",
                     Value::Record{
                         ValueField{ .mName = "index"_n, .mValue = Value( static_cast<f64>( *mMenuLink + 1 ) ) } } );
        ImGui::EndPopup();
    }
    ed::Resume();
}

void GraphView::Moved( span<const Node> nodes )
{
    // Kept when the mouse lets go, whole units: a file that reads well.
    if ( ImGui::IsMouseDown( ImGuiMouseButton_Left ) )
        return;
    size_t moved = 0;
    for ( const Node& node : nodes )
    {
        const ImVec2 position = ed::GetNodePosition( NodeIdOf( IndexOf( node.mName ) ) );
        const vec2 at( round( position.x ), round( position.y ) );
        if ( glm::length( at - On().mPut[node.mName] ) < 0.5f )
            continue;
        On().mPut[node.mName] = at;
        RunHere( "graph.place",
                 Value::Record{ ValueField{ .mName = "state"_n, .mValue = TextValue( node.mName ) },
                                ValueField{ .mName = "x"_n, .mValue = Value( static_cast<f64>( at.x ) ) },
                                ValueField{ .mName = "y"_n, .mValue = Value( static_cast<f64>( at.y ) ) } } );
        ++moved;
    }
    if ( moved > 1 and mPendingStep.empty() )
        mPendingStep = "Move States";
}

void GraphView::RunPending( DataDocument& document )
{
    const vector<pair<string, Value::Record>> pending = std::move( mPending );
    mPending.clear();
    const string step = std::move( mPendingStep );
    mPendingStep.clear();
    if ( pending.empty() )
        return;
    // The graph.* operators work on the active data document: this one.
    mProject.GetWorkspace().Activate( document );
    const vector<string> before = StateNames( *TryMachine( document.GetData(), mLayer ) );
    const bool grouped = not step.empty() and pending.size() > 1;
    if ( grouped )
        document.BeginGroup( step );
    for ( const auto& [op, args] : pending )
        if ( not mProject.Run( op, args ) )
            break;
    if ( grouped )
        document.EndGroup();
    if ( not mAddedLayer.empty() )
        ShowLayer( exchange( mAddedLayer, string() ) );
    // A state just added is the one selected; its layer may be gone.
    const auto machineMaybe = TryMachine( document.GetData(), mLayer );
    if ( not machineMaybe )
        return;
    const vector<string> after = StateNames( *machineMaybe );
    if ( after.size() == before.size() + 1 )
        for ( const string& name : after )
            if ( not ranges::contains( before, name ) )
                Select( name );
}

void GraphView::Live( const DataDocument& document )
{
    mLiveState.clear();
    mLiveEntity.clear();
    const auto playMaybe = mProject.TryPlaying();
    // No game playing: the preview's state, when it is shown.
    if ( not playMaybe )
    {
        const bool shown = mPreview and mPreviewShown and mPreview->ClipAlone().empty();
        if ( const auto stateMaybe = not shown        ? nullopt
                                     : mLayer.empty() ? mPreview->TryState()
                                                      : mPreview->TryLayerState( mLayer ) )
        {
            mLiveState = *stateMaybe;
            mLiveEntity = "the preview";
        }
        return;
    }
    const auto graphIdMaybe = mProject.GetCatalog().TryIdOf( document.GetPath() );
    if ( not graphIdMaybe )
        return;
    const Document& played = playMaybe->Played();
    const Scene& scene = played.GetScene();
    const auto plays = [&]( Entity entity ) {
        const auto animatorMaybe = scene.TryGet<Animator>( entity );
        return animatorMaybe and animatorMaybe->mGraph == *graphIdMaybe;
    };
    Entity entity = played.GetSelection().Active();
    if ( entity == Entity::Null or not scene.Alive( entity ) or not plays( entity ) )
    {
        entity = Entity::Null;
        for ( const Entity each : scene.EntitiesWith<Animator>() )
            if ( plays( each ) )
            {
                entity = each;
                break;
            }
    }
    if ( entity == Entity::Null )
        return;
    const AnimationWorld& animation = playMaybe->GetWorld().Get<AnimationWorld>();
    if ( const auto stateMaybe = mLayer.empty() ? animation.TryState( entity )
                                                : animation.TryLayerState( entity, mLayer ).value_or( nullopt ) )
    {
        mLiveState = *stateMaybe;
        mLiveEntity = PathOf( scene, entity ).mPath.String();
    }
}

GraphPreview& GraphView::Preview( const DataDocument& document )
{
    if ( not mPreview )
        mPreview = CreateScope<GraphPreview>( mProject, document );
    return *mPreview;
}

OptRef<GraphPreview> GraphView::TryPreview()
{
    return mPreview ? OptRef<GraphPreview>( *mPreview ) : nullopt;
}

void GraphView::PreviewControls( const DataDocument& document )
{
    GraphPreview& preview = Preview( document );
    const auto modelMaybe = preview.TryModel();
    const string model = modelMaybe ? string( modelMaybe->View() ) : "no model with clips";
    ImGui::SetNextItemWidth( -1.0f );
    if ( ImGui::BeginCombo( "##model", model.c_str() ) )
    {
        for ( const AssetPath& path : preview.Models() )
            if ( ImGui::Selectable( string( path.View() ).c_str(), modelMaybe and *modelMaybe == path ) )
                preview.SetModel( path );
        ImGui::EndCombo();
    }
    if ( not preview.Error().empty() )
        ImGui::TextColored( cRefused, "%s", preview.Error().c_str() );
    else if ( not preview.ClipAlone().empty() )
        ImGui::TextDisabled( "%s alone", preview.ClipAlone().c_str() );
    else if ( const auto stateMaybe = preview.TryState() )
        ImGui::TextDisabled( "playing %s", stateMaybe->c_str() );
    // The parameters as the document declares them, set here alone.
    if ( const OptRef<const Json> parametersMaybe = TryMember( document.GetData(), "parameters" ) )
        if ( const auto objectMaybe = parametersMaybe->TryAs<Json::Object>() )
            for ( const Json::Member& member : *objectMaybe )
            {
                ImGui::PushID( member.mKey.c_str() );
                if ( member.mValue.TryAs<f64>() )
                {
                    f32 value = preview.Parameter( member.mKey );
                    ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x * 0.5f );
                    if ( ImGui::DragFloat( "##value", &value, 0.01f, 0, 0, "%.2f" ) )
                        preview.SetParameter( member.mKey, value );
                    ImGui::SameLine();
                    ImGui::TextUnformatted( member.mKey.c_str() );
                }
                else if ( member.mValue.TryAs<bool>() )
                {
                    bool on = preview.Parameter( member.mKey ) != 0.0f;
                    if ( ImGui::Checkbox( member.mKey.c_str(), &on ) )
                        preview.SetParameter( member.mKey, on ? 1.0f : 0.0f );
                }
                else if ( ImGui::SmallButton( member.mKey.c_str() ) )
                    preview.Trigger( member.mKey );
                ImGui::PopID();
            }
}

vec2 GraphView::TimelineAt( f32 share ) const
{
    return vec2( glm::mix( mTimelineLow.x, mTimelineHigh.x, share ), ( mTimelineLow.y + mTimelineHigh.y ) * 0.5f );
}

f32 GraphView::TimelineHeight() const
{
    return ImGui::GetFrameHeightWithSpacing() + ImGui::GetFontSize() * 4.5f;
}

void GraphView::Timeline( const DataDocument& document )
{
    GraphPreview& preview = Preview( document );
    const auto playingMaybe = preview.TryPlaying();
    // The clips of the state selected, or what the graph plays.
    vector<string> clips;
    if ( const auto machineMaybe = TryMachine( document.GetData(), mLayer );
         machineMaybe and not mSelectedState.empty() )
        if ( const auto statesMaybe = TryMember( *machineMaybe, "states" ) )
            if ( const auto stateMaybe = TryMember( *statesMaybe, mSelectedState ) )
                clips = ClipsOf( *stateMaybe );
    if ( clips.empty() and playingMaybe and preview.ClipAlone().empty() )
        clips.push_back( playingMaybe->mClip );
    const string about = mLayer + "/" + mSelectedState;
    if ( mTimelineFor != about or mTimelineClip.empty() or ( mSelectedState.empty() and preview.ClipAlone().empty() ) or
         ( not mSelectedState.empty() and not clips.empty() and not ranges::contains( clips, mTimelineClip ) ) )
    {
        mTimelineFor = about;
        if ( const string clip = clips.empty() ? mTimelineClip : clips.front(); clip != mTimelineClip )
        {
            mTimelineClip = clip;
            mTimelineLength = mProject.TryClipLength( clip ).value_or( 0.0f );
            mDraggedEvent.reset();
        }
    }
    if ( mTimelineClip.empty() )
        return;

    ImGui::PushID( "timeline" );
    const bool alone = preview.ClipAlone() == mTimelineClip;
    const bool going = alone and not preview.ClipHeld();
    const f32 phase = playingMaybe and playingMaybe->mClip == mTimelineClip ? playingMaybe->mPhase : 0.0f;
    if ( ImGui::SmallButton( going ? "Stop" : "Play Clip" ) )
    {
        if ( going )
            preview.HoldClip( mTimelineClip, phase );
        else
            preview.PlayClip( mTimelineClip );
    }
    if ( not preview.ClipAlone().empty() )
    {
        ImGui::SameLine();
        if ( ImGui::SmallButton( "Play Graph" ) )
            preview.PlayGraph();
    }
    ImGui::SameLine();
    if ( clips.size() > 1 )
    {
        ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x * 0.6f );
        if ( ImGui::BeginCombo( "##clip", mTimelineClip.c_str() ) )
        {
            for ( const string& clip : clips )
                if ( ImGui::Selectable( clip.c_str(), clip == mTimelineClip ) and clip != mTimelineClip )
                {
                    mTimelineClip = clip;
                    mTimelineLength = mProject.TryClipLength( clip ).value_or( 0.0f );
                    if ( not preview.ClipAlone().empty() )
                        preview.HoldClip( clip, phase );
                }
            ImGui::EndCombo();
        }
    }
    else
        ImGui::TextUnformatted( mTimelineClip.c_str() );
    ImGui::SameLine();
    ImGui::TextDisabled( "%.2f / %.2f s", static_cast<f64>( phase * mTimelineLength ),
                         static_cast<f64>( mTimelineLength ) );

    vector<pair<f64, string>> events = EventsOf( document.GetData(), mTimelineClip );
    const auto set = [&]( const vector<pair<f64, string>>& to ) {
        Value::List list;
        for ( const auto& [time, name] : to )
            list.push_back( Value( Value::List{ Value( time ), TextValue( name ) } ) );
        Run( "graph.set_events",
             Value::Record{ ValueField{ .mName = "clip"_n, .mValue = TextValue( mTimelineClip ) },
                            ValueField{ .mName = "events"_n, .mValue = Value( std::move( list ) ) } } );
    };

    // The line: a tick each tenth of a second, the events over it, where the
    // clip is.
    const f32 unit = ImGui::GetFontSize();
    const vec2 size( max( ImGui::GetContentRegionAvail().x, unit * 4.0f ), unit * 2.6f );
    const ImVec2 at = ImGui::GetCursorScreenPos();
    ImGui::InvisibleButton( "line", ImVec2( size.x, size.y ) );
    const bool hovered = ImGui::IsItemHovered();
    mTimelineLow = vec2( at.x + unit * 0.5f, at.y );
    mTimelineHigh = vec2( at.x + size.x - unit * 0.5f, at.y + size.y );
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    const f32 middle = ( mTimelineLow.y + mTimelineHigh.y ) * 0.5f;
    draw.AddRectFilled( at, ImVec2( at.x + size.x, at.y + size.y ), ImGui::GetColorU32( ImGuiCol_FrameBg ), 3.0f );
    if ( mTimelineLength > 0 and mTimelineLength < 60.0f )
        for ( u32 tick = 0; static_cast<f32>( tick ) * 0.1f <= mTimelineLength; ++tick )
        {
            const f32 x = TimelineAt( static_cast<f32>( tick ) * 0.1f / mTimelineLength ).x;
            draw.AddLine( ImVec2( x, mTimelineHigh.y - ( tick % 10 == 0 ? unit * 0.6f : unit * 0.3f ) ),
                          ImVec2( x, mTimelineHigh.y ), ImGui::GetColorU32( ImGuiCol_TextDisabled ) );
        }
    const f32 mouse = ImGui::GetIO().MousePos.x;
    const f32 share = clamp( ( mouse - mTimelineLow.x ) / max( mTimelineHigh.x - mTimelineLow.x, 1.0f ), 0.0f, 1.0f );
    opt<size_t> underMaybe;
    f32 nearest = unit * 0.5f;
    for ( size_t e = 0; e < events.size(); ++e )
        if ( const f32 off = abs( TimelineAt( static_cast<f32>( events[e].first ) ).x - mouse ); off < nearest )
        {
            nearest = off;
            underMaybe = e;
        }

    if ( ImGui::IsItemActivated() )
    {
        mDraggedEvent = underMaybe;
        mScrubbing = not underMaybe;
        if ( underMaybe )
            mDraggedTo = static_cast<f32>( events[*underMaybe].first );
    }
    if ( hovered and not underMaybe and ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) )
    {
        vector<pair<f64, string>> edited = events;
        edited.emplace_back( Thousandth( share ), "event" );
        set( edited );
        mScrubbing = false;
    }
    if ( ImGui::IsItemActive() )
    {
        // Past where it was taken: a click alone moves nothing.
        if ( mDraggedEvent and ImGui::IsMouseDragging( ImGuiMouseButton_Left, 2.0f ) )
            mDraggedTo = share;
        // The pose at an event as it is moved, as well as at the time.
        if ( mScrubbing or mDraggedEvent )
            preview.HoldClip( mTimelineClip, mDraggedEvent ? mDraggedTo : share );
    }
    else if ( mDraggedEvent )
    {
        // Set as the mouse lets go: one step.
        if ( const size_t e = *mDraggedEvent;
             e < events.size() and abs( events[e].first - static_cast<f64>( mDraggedTo ) ) > 1e-4 )
        {
            events[e].first = Thousandth( mDraggedTo );
            set( events );
        }
        mDraggedEvent.reset();
    }
    else
        mScrubbing = false;

    for ( size_t e = 0; e < events.size(); ++e )
    {
        const bool taken = mDraggedEvent == e;
        const f32 x = TimelineAt( taken ? mDraggedTo : static_cast<f32>( events[e].first ) ).x;
        const ImU32 color =
            ImGui::GetColorU32( taken or ( hovered and underMaybe == e ) ? cEntry : EditorColor::cScript );
        draw.AddLine( ImVec2( x, mTimelineLow.y ), ImVec2( x, mTimelineHigh.y ), color, 2.0f );
        draw.AddTriangleFilled( ImVec2( x - 4, mTimelineLow.y ), ImVec2( x + 4, mTimelineLow.y ),
                                ImVec2( x, mTimelineLow.y + 7 ), color );
        draw.PushClipRect( at, ImVec2( at.x + size.x, at.y + size.y ), true );
        draw.AddText( ImVec2( x + 5, mTimelineLow.y + ( e % 2 == 0 ? 0.0f : unit * 0.9f ) ), color,
                      events[e].second.c_str() );
        draw.PopClipRect();
    }
    const f32 now = TimelineAt( phase ).x;
    draw.AddLine( ImVec2( now, mTimelineLow.y ), ImVec2( now, mTimelineHigh.y ),
                  ImGui::GetColorU32( EditorColor::cLive ), 1.5f );
    draw.AddCircleFilled( ImVec2( now, middle ), 3.5f, ImGui::GetColorU32( EditorColor::cLive ) );

    if ( hovered and underMaybe and ImGui::IsMouseClicked( ImGuiMouseButton_Right ) )
    {
        mMenuEvent = *underMaybe;
        mEventName = events[*underMaybe].second;
        ImGui::OpenPopup( "event" );
    }
    else if ( hovered and not mDraggedEvent and not mScrubbing and not ImGui::IsPopupOpen( "event" ) )
    {
        if ( underMaybe )
            ImGui::SetTooltip( "%s at %.3f (%.2f s): drag it; right click to name or delete it",
                               events[*underMaybe].second.c_str(), events[*underMaybe].first,
                               events[*underMaybe].first * static_cast<f64>( mTimelineLength ) );
        else
            ImGui::SetTooltip( "Drag to look through the clip, double click to add an event" );
    }
    if ( ImGui::BeginPopup( "event" ) )
    {
        if ( ImGui::IsWindowAppearing() )
            ImGui::SetKeyboardFocusHere();
        ImGui::SetNextItemWidth( unit * 9.0f );
        const bool named = ImGui::InputText( "Name", &mEventName, ImGuiInputTextFlags_EnterReturnsTrue );
        const bool deleted = ImGui::MenuItem( "Delete Event" );
        if ( ( ( named and not mEventName.empty() ) or deleted ) and mMenuEvent < events.size() )
        {
            if ( deleted )
                events.erase( events.begin() + static_cast<ptrdiff_t>( mMenuEvent ) );
            else
                events[mMenuEvent].second = mEventName;
            set( events );
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::PopID();
}

GraphView& GraphViewOf( EditorProject& project, DataDocument& document )
{
    if ( not document.TryView() )
        document.SetView( CreateScope<GraphView>( project ) );
    // The editor gives a graph's document no other view.
    return static_cast<GraphView&>( *document.TryView() );
}
}
