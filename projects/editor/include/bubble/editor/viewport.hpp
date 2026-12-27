#pragma once
#include "bubble/editing/terrains.hpp"
#include "bubble/editor/editor_camera.hpp"
#include "bubble/editor/editor_preferences.hpp"
#include "bubble/editor/editor_project.hpp"
#include "bubble/render/debug_draw.hpp"
#include "bubble/render/gpu/renderer.hpp"
#include "bubble/types/matrix.hpp"
#include "bubble/world/world.hpp"

namespace bubble
{
// What a click on `picked` in the viewport selects: an instance of a prefab
// whole; with it or a part of it active, the part.
Entity PickTarget( const Scene& scene, const Selection& selection, Entity picked );

// What the viewport's gizmo does to the active entity.
enum class GizmoTool : u8
{
    Move,
    Turn,
    Scale,
};

// A transform's matrix back into where, how turned and how large: what the
// gizmo's matrix is written to a transform as.
struct Decomposed
{
    vec3 mPosition{ 0.0f };
    quat mRotation{ 1.0f, 0.0f, 0.0f, 0.0f };
    vec3 mScale{ 1.0f };
};
Decomposed Decompose( const mat4& matrix );

// A turn's angles - radians, Y, X, Z, as a transform keeps them - nearest
// `previous`: of the two triples that make it, each angle a whole turn
// either way, the one a person sees go on from where it was, not jump.
vec3 AnglesNear( const quat& rotation, vec3 previous );

// What a gizmo's drag of the active entity, from `before` to `after` in the
// world, does to each of `selected` with a transform - the topmost of them,
// as what is under one goes with it -: moved and turned with it about the
// active one, scaled as it is along its own axes. Each the transform's own
// values to set, in its parent's space.
vector<pair<Entity, Decomposed>> MovedTogether( const Scene& scene,
                                                span<const Entity> selected,
                                                Entity active,
                                                const mat4& before,
                                                const mat4& after,
                                                GizmoTool tool );

// What a rectangle drawn over the picture takes: each of `boxes` - an
// entity and its box in the world - whose box seen through `viewProjection`
// falls in it, the rectangle and the picture in the same units.
vector<Entity> InRectangle( span<const pair<Entity, pair<vec3, vec3>>> boxes,
                            const mat4& viewProjection,
                            vec2 size,
                            vec2 from,
                            vec2 to );

// What the viewport's gizmo does to the active entity.

// An entity the viewport marks with an icon where it stands - what the
// picture does not show by itself: TryMarkerOf -, on the picture.
struct Marker
{
    Entity mEntity = Entity::Null;
    string_view mIcon;
    vec2 mAt{ 0.0f };
};
// The scene's markers seen through `viewProjection` on a picture `size`
// across, the nearest last - drawn over the rest -; none behind the eye or
// off the picture by more than a marker's size.
vector<Marker> MarkersOf( const Scene& scene, const mat4& viewProjection, vec2 size );
// The marker a click at `at` takes, `radius` from a marker's middle: the
// one drawn over the rest there.
opt<Entity> TryMarkerAt( span<const Marker> markers, vec2 at, f32 radius );

// The floor's grid under `camera`: on y = 0 around its focus, a line every
// step - the power of ten that makes its distance a few dozen steps across -,
// a brighter one every ten steps, the X axis red and the Z axis blue; in
// pieces that fade out fifty steps from the focus.
vector<DebugLine> FloorGrid( const EditorCamera& camera );

// The brush the viewport shapes a terrain with.
struct SculptBrush
{
    BrushTool mTool = BrushTool::Raise;
    // Meters.
    f32 mRadius = 8.0f;
    // 0 to 1: how fast it does what it does.
    f32 mStrength = 0.4f;
    // For Paint, from 0.
    u32 mLayer = 1;
};
// What a dab of it held for `dt` seconds amounts to: the brush operator's
// `amount`.
f32 AmountOf( const SculptBrush& brush, f32 dt );

// The panel that shows the active document's world through the editor's
// camera: a picture the panel's size in pixels. The mouse over it drives the
// camera - the right button held flies it: the mouse turns the view, W, A,
// S, D and Q, E move it, Shift faster, the wheel sets the speed; alt and the
// left button go round the selection, the middle one slides the view, the
// wheel brings it closer to what is under the mouse, F frames the
// selection -; a click picks what is drawn
// there - an instance of a prefab first, a part of it at the second click,
// ctrl flipping it in the selection; an element of the scene's UI before
// what is behind it, one selected and placed by left and top dragged -, a
// rectangle drawn selects what is in it; the gizmo moves, turns or scales the active entity and
// the rest selected with it (W, E, R; X its axes or the world's; ctrl snaps), each drag one step; a prefab or a model
// dropped from the assets panel stands on the ground under the mouse. What is selected shows its box, its colliders, a
// light its reach, a camera its view; a terrain active is shaped with a
// brush while Sculpt is on (B): the left button lays it on, ctrl turns
// raising into lowering, [ and ] size it; the scene's UI over the picture, laid
// out for its size (UI). A game played is shown through its
// own camera with its UI over it, and only looked at: the mouse and the
// keys are the game's.
class Viewport
{
public:
    Viewport( EditorProject& project, Gpu& gpu, Renderer& renderer );
    Viewport( const Viewport& ) = delete;
    Viewport& operator=( const Viewport& ) = delete;

    // Each frame, before the world's: a pick come back from the GPU
    // selected, a drag of the gizmo that ended closing its step, and what
    // the editor draws over the selection handed to the world's debug
    // drawing.
    void Prepare( OptRef<Document> documentMaybe, OptRef<World> worldMaybe );
    // Its widgets, inside an ImGui window: the picture last drawn - made
    // again here when the panel's size changed, before ImGui's lists name it
    // -, the tools, the gizmo, `camera` moved and picks made by the mouse. A
    // world with no scene document - a material's preview - is only looked
    // at.
    void Show( OptRef<Document> documentMaybe, EditorCamera& camera );
    // The preferences it follows from now on: how the camera turns, flies,
    // zooms and sees, the markers' size; the grid and the UI as it starts.
    void Prefer( const EditorPreferences& preferences );
    // `world` drawn into the picture, as `camera` sees it now: after the
    // widgets, before ImGui's lists are drawn.
    void Draw( World& world, const EditorCamera& camera );

    const GpuTexture& Picture() const { return mPicture; }
    GizmoTool Tool() const { return mTool; }
    // The left button shapes the terrain that is active.
    bool Sculpts() const { return mSculpt; }
    void SetSculpting( bool on ) { mSculpt = on; }
    SculptBrush& GetBrush() { return mBrush; }
    // Where the picture was last shown, in ImGui's units - the window's.
    vec2 Corner() const { return mCorner; }
    vec2 Size() const { return mSize; }
    // A game shown through its own camera, as last shown: what has its input.
    bool ShowsGame() const { return mPlayed; }
    // The mouse's move as the platform tells of it, in the window's units:
    // what turns the camera, on through a held cursor. Each event's, before
    // the frame's widgets.
    void MouseMoved( vec2 moved ) { mMouseMoved += moved; }
    // The camera steered by a held button - flying, going round -: the
    // cursor held for it, as a game's camera holds it.
    bool Steers() const { return mFlying or mOrbitPivotMaybe.has_value(); }
    // The camera goes to what is selected, once the next Prepare knows its
    // box: there in a moment, unless something else moves it meanwhile.
    void GoToSelection() { mGo = GoState::Asked; }

private:
    enum class GoState : u8
    {
        None,
        Asked,
        // The boxes are the selection's.
        Ready,
    };
    // On its way: the camera's focus and distance, from and to, and how much
    // of the way is behind. What it was put at last - otherwise, somebody
    // else has moved it.
    struct Going
    {
        vec3 mFromFocus{ 0.0f };
        f32 mFromDistance = 0;
        vec3 mToFocus{ 0.0f };
        f32 mToDistance = 0;
        f32 mShare = 0;
        vec3 mFocus{ 0.0f };
        f32 mDistance = 0;
    };
    struct UiBoxShown
    {
        Entity mEntity;
        vec2 mMin{ 0.0f };
        vec2 mMax{ 0.0f };
        f32 mToCanvas = 1;
        // It draws something of its own; else it only holds others.
        bool mDraws = false;
    };
    struct UiDragging
    {
        Entity mEntity;
        vec2 mFrom{ 0.0f };
        f32 mLeft = 0;
        f32 mTop = 0;
        f32 mToCanvas = 1;
    };
    // `terrain`: one is active, and may be sculpted.
    void Tools( bool terrain );
    // The camera flown on the right button, gone round the selection on alt
    // and the left one, by the platform's `moved` - the picture's pixels.
    void Steer( OptRef<Document> documentMaybe, EditorCamera& camera, vec2 moved );
    // Neither: the picture not shown, or the game's.
    void StopSteering()
    {
        mFlying = false;
        mOrbitPivotMaybe.reset();
        mAltPressMaybe.reset();
        mGo = GoState::None;
        mGoingMaybe.reset();
    }
    void Keys( Document& document );
    void Gizmo( Document& document, const EditorCamera& camera, vec2 corner, vec2 size );
    // The terrain the brush is for: the active entity's, while sculpting.
    opt<pair<Entity, AssetId>> TrySculpted( const Document& document ) const;
    // The brush over the picture, laid on while the left button is down: a
    // stroke one step.
    void Sculpt( Document& document, const EditorCamera& camera, pair<Entity, AssetId> terrain );
    // Its tools under the viewport's own.
    void SculptTools( Document& document, pair<Entity, AssetId> terrain );
    void Picked( Document& document, Entity entity );
    // What a rectangle over the picture took, selected - added with ctrl.
    void Rectangle( Document& document, const EditorCamera& camera, vec2 from, vec2 to );
    void Markers( const Document& document, const EditorCamera& camera );
    // The mouse's move as the preferences turn the camera by it.
    vec2 Turned( vec2 moved ) const;
    // A marker's disc on the screen, which a click takes.
    f32 MarkerRadius() const;
    // The innermost UI element that draws something at a point of the
    // picture: a click goes through one that only holds others.
    OptRef<const UiBoxShown> TryUiAt( vec2 at ) const;
    // A drag of an element going on: its left and top set, one step.
    void UiDrag( Document& document );
    void Helpers( Document& document, World& world );
    // Each light and camera of the scene marked where it stands; not a
    // camera at `eye`, looked through.
    static void Icons( const Scene& scene, DebugDraw& draw, vec3 eye );
    // What is under `at`, in the picture's units: a marker first, the UI over
    // the picture next, what is drawn behind them else - the GPU answers that
    // later. Picked takes it.
    void PickAt( Document& document, vec2 at );
    // The box along the world's axes around the models selected, as the last
    // frame gathered them; with none, around the places of what is selected
    // and under it. Nothing for what has no place: the UI.
    opt<pair<vec3, vec3>> TrySelectionBox( const Document& document ) const;
    // The camera on its way to the selection's box, near enough for it to
    // fill the view, turned as it is.
    void Go( const Document& document, EditorCamera& camera );
    // Where the ground - the plane y = 0 - is under `mouse`, in the window's
    // units; the camera's focus when the ground is not under it.
    static vec3 GroundAt( const EditorCamera& camera, vec2 mouse, vec2 corner, vec2 size );
    // From the eye through `mouse`: where from, and which way.
    static pair<vec3, vec3> RayAt( const EditorCamera& camera, vec2 mouse, vec2 corner, vec2 size );

    EditorProject& mProject;
    Gpu& mGpu;
    Renderer& mRenderer;
    RenderView mView;
    GpuTexture mPicture;
    GizmoTool mTool = GizmoTool::Move;
    bool mLocal = false;
    // The floor's grid: asked for, and drawn - a scene's document is shown.
    bool mGrid = true;
    bool mGridShown = false;
    // The scene's UI the same way: its canvases laid out for the picture.
    bool mUi = true;
    bool mUiShown = false;
    // A game played is shown - through its camera, its UI over it - unless
    // looked around in with the editor's camera.
    bool mGamePlayed = false;
    bool mPlayed = false;
    bool mFreeCamera = false;
    vec2 mCorner{ 0.0f };
    vec2 mSize{ 0.0f };
    // Where the camera was when last shown.
    vec3 mEye{ 0.0f };
    // The mouse's moves the platform told of since the last frame.
    vec2 mMouseMoved{ 0.0f };
    // Flying on the right button; going round a point on alt and the left.
    bool mFlying = false;
    opt<vec3> mOrbitPivotMaybe;
    // Where alt and the left button were pressed, while the mouse has hardly
    // moved since - by how much -: let go so, it was a click, which goes to
    // what it is on. Nothing once it goes round.
    opt<vec2> mAltPressMaybe;
    vec2 mAltMoved{ 0.0f };
    GoState mGo = GoState::None;
    opt<Going> mGoingMaybe;
    // The pick on its way is such a click's.
    bool mPickGoes = false;
    // A drag of the gizmo under way: one step of the document's history.
    bool mGizmoHeld = false;
    bool mSculpt = false;
    SculptBrush mBrush;
    // A stroke of it under way, and the height it began at: what Flatten
    // brings the ground to.
    opt<f32> mStrokeMaybe;
    TerrainHills mHills;
    f32 mSlopeAngle = 35.0f;
    // The gizmo drawn last frame. ImGuizmo's state is one for the process
    // and stays as it was drawn last: with nothing selected now, or another
    // viewport's, what it says the mouse is over is not here.
    bool mGizmoShown = false;
    // A press of the left button on the picture, where: a pick if it comes
    // up close by.
    opt<vec2> mPressedAt;
    bool mPickToggles = false;
    // The world's things as the last frame gathered them: the selected ones,
    // what F frames; all of them, what a rectangle takes.
    vector<pair<Entity, pair<vec3, vec3>>> mBoxes;
    vector<pair<Entity, pair<vec3, vec3>>> mAllBoxes;
    // The screen UI's elements as last laid out over the picture, in its
    // units, and how many of their canvas's pixels one of them is: a click
    // on one picks it before what is drawn behind.
    vector<UiBoxShown> mUiBoxes;
    // The markers as last drawn, where a click takes them before the rest.
    vector<Marker> mMarkers;
    // What the preferences said last: the camera, the markers' icon.
    CameraPreferences mCamera;
    f32 mMarkerIcon = 24.0f;
    bool mPreferred = false;
    // A selected element dragged by its left and top: where the mouse and
    // they started.
    opt<UiDragging> mUiDragMaybe;
};
}
