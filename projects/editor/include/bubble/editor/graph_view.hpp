#pragma once
#include "bubble/editing/data_document.hpp"
#include "bubble/editor/editor_project.hpp"
#include "bubble/editor/graph_preview.hpp"
#include "bubble/types/math.hpp"

namespace bubble
{
// The states and transitions shown: a layer's of the graph, or its own when
// `layer` is empty; nothing when it has no such layer.
OptRef<const Json> TryMachine( const Json& graph, string_view layer );
// What comes before "states" in a path to them.
string MachinePrefix( string_view layer );

// What shows an animation graph's document: its states as nodes on a canvas
// - the any state and the return beside them -, its transitions as links
// from a node's right to another's left, each node where the document keeps
// it (editor.states, editor.any, editor.return). The mouse pans and zooms,
// adds a state from the canvas's menu, draws a transition between two nodes,
// moves nodes - several at once one step - and deletes what is selected, all
// through graph.* operators; the inspector shows what is selected. While a
// game plays, the state an animator of this graph plays there - the one
// selected in the game's tree, or the first - is lit; with none, the
// preview's - the graph played on a model beside the canvas, its parameters
// set by hand - or one clip of it, held by its time, with its events on a
// line to drag. The graph's layers are tabs over the canvas, each a canvas
// of its own.
class GraphView final : public DocumentView
{
public:
    explicit GraphView( EditorProject& project );
    ~GraphView() override;

    // Its widgets, inside an ImGui window, as large as what is left of it.
    void Show( DataDocument& document );

    // Whose states are on the canvas: a layer's, or empty for the graph's own.
    const string& Layer() const { return mLayer; }
    void ShowLayer( string layer );
    // The middle of a layer's tab on the screen, as last drawn; "+" the one
    // that adds a layer.
    opt<vec2> TryTabOnScreen( string_view layer ) const;

    // What is selected on the canvas: one state by its name, or one
    // transition by its position from 1.
    const string& SelectedState() const { return mSelectedState; }
    opt<size_t> SelectedTransition() const { return mSelectedTransition; }
    // A node selected - a state's, "*", "return" - as of the next Show:
    // the state the inspector renamed keeps its selection.
    void Select( string node );
    // Where a node stood when last drawn, in the canvas's units; its middle
    // on the screen, in ImGui's.
    opt<vec2> TryNodeAt( string_view node ) const;
    opt<vec2> TryNodeOnScreen( string_view node ) const;
    // The state lit as last shown, and whose it is: empty while no game
    // plays the graph.
    const string& LiveState() const { return mLiveState; }
    const string& LiveEntity() const { return mLiveEntity; }

    // The graph played on a model beside the canvas: shown or not, made the
    // first time it is asked for.
    bool PreviewShown() const { return mPreviewShown; }
    void ShowPreview( bool shown ) { mPreviewShown = shown; }
    GraphPreview& Preview( const DataDocument& document );
    OptRef<GraphPreview> TryPreview();
    // The preview's widgets, in an ImGui window: the model it plays on, the
    // state, the parameters.
    void PreviewControls( const DataDocument& document );
    // The time of the clip looked at, its events on it, as wide as the window;
    // and how high that is.
    void Timeline( const DataDocument& document );
    f32 TimelineHeight() const;

    // The clip on the timeline: the state's selected on the canvas, or the
    // one that plays; one picked by hand while that state stays.
    const string& TimelineClip() const { return mTimelineClip; }
    // Where a share of the clip is on the timeline, on the screen.
    vec2 TimelineAt( f32 share ) const;

private:
    struct Canvas;
    struct Node;

    u32 IndexOf( const string& node );
    Canvas& On() const;
    void Layers( const DataDocument& document );
    // An operator on the states shown: the layer named.
    void RunHere( string_view op, Value::Record args );
    // The state an animator of the graph plays in the game, if one does.
    void Live( const DataDocument& document );
    void Nodes( const DataDocument& document, span<const Node> nodes );
    void Links( const DataDocument& document );
    void Create();
    void Delete();
    void Menus( const DataDocument& document );
    // Nodes the mouse let go of somewhere else than the document keeps them.
    void Moved( span<const Node> nodes );
    void Run( string_view op, Value::Record args );
    void RunPending( DataDocument& document );

    EditorProject& mProject;
    // One a layer, made as it is first shown; the graph's own under "".
    hmap<string, Scope<Canvas>> mCanvases;
    string mLayer;
    // A layer asked for, until its tab is the one on.
    opt<string> mShowLayerMaybe;
    hmap<string, vec2> mTabs;
    string mLayerName;
    // One being added, shown once it is there.
    string mAddedLayer;
    string mSelectedState;
    opt<size_t> mSelectedTransition;
    string mLiveState;
    string mLiveEntity;
    Scope<GraphPreview> mPreview;
    bool mPreviewShown = false;
    string mSelect;
    // The timeline: its clip and its length, picked for which state, where it
    // is drawn, and what the mouse has hold of there - an event, or the time.
    string mTimelineClip;
    f32 mTimelineLength = 0;
    string mTimelineFor;
    vec2 mTimelineLow{ 0.0f };
    vec2 mTimelineHigh{ 0.0f };
    opt<size_t> mDraggedEvent;
    f32 mDraggedTo = 0;
    bool mScrubbing = false;
    size_t mMenuEvent = 0;
    string mEventName;
    vec2 mMenuAt{ 0.0f };
    string mMenuNode;
    opt<size_t> mMenuLink;
    vector<pair<string, Value::Record>> mPending;
    string mPendingStep;
};

// The graph document's view, made the first time it is asked for.
GraphView& GraphViewOf( EditorProject& project, DataDocument& document );
}
