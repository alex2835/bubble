#include "bubble/editor/viewport.hpp"
#include "bubble/audio/audio.hpp"
#include "bubble/core/log.hpp"
#include "bubble/editor/assets_panel.hpp"
#include "bubble/editor/editor_icons.hpp"
#include "bubble/editor/editor_style.hpp"
#include "bubble/editor/imgui_backend.hpp"
#include "bubble/editor/panel.hpp"
#include "bubble/navigation/navigation.hpp"
#include "bubble/physics/physics.hpp"
#include "bubble/render/debug_draw.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/render/terrain.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scene/prefab_link.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/matrix.hpp"
#include "bubble/ui/ui.hpp"
#include "bubble/world/transform.hpp"
#include <glm/ext/matrix_clip_space.hpp>
#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>

// After ImGui's own header, which it takes as given.
#include <ImGuizmo.h>

namespace bubble
{
namespace
{
// The accent, `alpha` of it over what is under.
ImU32 FadedAccent( f32 alpha )
{
    const ImVec4 accent = EditorColor::Accent();
    return ImGui::GetColorU32( ImVec4( accent.x, accent.y, accent.z, alpha ) );
}

// The line around what is selected: the accent, lighter, to stand out of any
// picture.
Color SelectedColor()
{
    const ImVec4 accent = EditorColor::Accent();
    const auto lighter = []( f32 channel ) { return channel + ( 1.0f - channel ) * 0.35f; };
    return Color{ .mR = lighter( accent.x ), .mG = lighter( accent.y ), .mB = lighter( accent.z ), .mA = 1.0f };
}
constexpr Color cCollider{ .mR = 0.35f, .mG = 1.0f, .mB = 0.45f, .mA = 1.0f };
constexpr Color cLight{ .mR = 1.0f, .mG = 0.9f, .mB = 0.4f, .mA = 1.0f };
constexpr Color cWind{ .mR = 0.75f, .mG = 0.95f, .mB = 0.85f, .mA = 1.0f };
constexpr Color cEcho{ .mR = 0.75f, .mG = 0.55f, .mB = 1.0f, .mA = 1.0f };
constexpr Color cWater{ .mR = 0.3f, .mG = 0.65f, .mB = 1.0f, .mA = 1.0f };
constexpr Color cDecal{ .mR = 0.45f, .mG = 0.8f, .mB = 1.0f, .mA = 1.0f };
constexpr Color cJoint{ .mR = 1.0f, .mG = 0.45f, .mB = 0.9f, .mA = 1.0f };
// A navmesh: where its ground ends, and the lines within it; an agent's way.
constexpr Color cGroundEnd{ .mR = 0.25f, .mG = 0.75f, .mB = 1.0f, .mA = 1.0f };
constexpr Color cGround{ .mR = 0.1f, .mG = 0.32f, .mB = 0.45f, .mA = 1.0f };
constexpr Color cWay{ .mR = 1.0f, .mG = 0.65f, .mB = 0.2f, .mA = 1.0f };
constexpr Color cCamera{ .mR = 0.85f, .mG = 0.85f, .mB = 0.85f, .mA = 1.0f };
// What marks a light or a camera that is not selected, and how large.
constexpr Color cIcon{ .mR = 0.75f, .mG = 0.7f, .mB = 0.45f, .mA = 1.0f };
constexpr f32 cIconSize = 0.2f;
// A press that came up nearer than this, in the window's units, is a click.
constexpr f32 cClickSlop = 4.0f;
// The same with the cursor held for the camera, where the moves are the
// mouse's own: a hand that clicks makes several.
constexpr f32 cHeldSlop = 16.0f;
// How long the camera is on its way to what it goes to.
constexpr f32 cGoSeconds = 0.25f;
// Around a place with no model, in meters each way: what is shown of it.
constexpr f32 cPlaceSize = 1.0f;
constexpr int cCircleSegments = 24;

Value::Record EntitiesArgs( const Scene& scene, Entity entity )
{
    return Value::Record{ ValueField{ .mName = "entities"_n,
                                      .mValue = Value( Value::List{ Value( PathOf( scene, entity ) ) } ) } };
}

// A circle about `centre` in the plane of `u` and `v`, which are as long as
// its radius.
void Circle( DebugDraw& draw, vec3 centre, vec3 u, vec3 v, Color color )
{
    vec3 last = centre + u;
    for ( int at = 1; at <= cCircleSegments; ++at )
    {
        const f32 angle = 6.2831853f * static_cast<f32>( at ) / cCircleSegments;
        const vec3 next = centre + u * cos( angle ) + v * sin( angle );
        draw.Line( last, next, color );
        last = next;
    }
}

// Upright along `world`'s Y, `height` from end to end, its centre `lift`
// above the origin: two rings, their caps, four sides.
// A joint where it holds: its anchor, its axis, a hinge's turn - its limits
// when it has them -, a slider's travel, a rope to its other end.
void JointLines( const Scene& scene, DebugDraw& draw, Entity entity, const mat4& world, const Joint& joint )
{
    const vec3 anchor( world * vec4( joint.mAnchor, 1.0f ) );
    const vec3 axis =
        glm::length( joint.mAxis ) > 0.0f ? glm::normalize( mat3( world ) * joint.mAxis ) : vec3( 1.0f, 0.0f, 0.0f );
    const vec3 across = glm::normalize( glm::abs( axis.y ) < 0.9f ? glm::cross( axis, vec3( 0.0f, 1.0f, 0.0f ) )
                                                                  : glm::cross( axis, vec3( 1.0f, 0.0f, 0.0f ) ) );
    const vec3 other = glm::cross( axis, across );
    draw.Sphere( anchor, 0.06f, cJoint );
    const bool limited = joint.mMin < joint.mMax;
    if ( joint.mKind == "slider"_n and limited )
        draw.Line( anchor + axis * joint.mMin, anchor + axis * joint.mMax, cJoint );
    else if ( joint.mKind != "distance"_n )
        draw.Line( anchor - axis * 0.4f, anchor + axis * 0.4f, cJoint );
    if ( joint.mKind == "hinge"_n )
    {
        const f32 radius = 0.3f;
        if ( limited )
        {
            // The arc it may turn through, from its rest along `across`.
            constexpr int cSteps = 16;
            vec3 last = anchor + ( across * cos( joint.mMin ) + other * sin( joint.mMin ) ) * radius;
            draw.Line( anchor, last, cJoint );
            for ( int step = 1; step <= cSteps; ++step )
            {
                const f32 angle = joint.mMin + ( joint.mMax - joint.mMin ) * static_cast<f32>( step ) / cSteps;
                const vec3 next = anchor + ( across * cos( angle ) + other * sin( angle ) ) * radius;
                draw.Line( last, next, cJoint );
                last = next;
            }
            draw.Line( anchor, last, cJoint );
        }
        else
            Circle( draw, anchor, across * radius, other * radius, cJoint );
    }
    // What it holds to: the other end of a rope, or the connected entity.
    opt<vec3> toMaybe;
    if ( joint.mConnected.mPath.Empty() )
    {
        if ( joint.mKind == "distance"_n )
            toMaybe = joint.mConnectedAnchor;
    }
    else if ( const auto targetMaybe = TryResolve( scene, joint.mConnected, entity ) )
    {
        const mat4 targetWorld = ComputeWorldMatrix( scene, *targetMaybe );
        toMaybe = joint.mKind == "distance"_n ? vec3( targetWorld * vec4( joint.mConnectedAnchor, 1.0f ) )
                                              : vec3( targetWorld[3] );
    }
    if ( toMaybe )
        draw.Line( anchor, *toMaybe, cJoint );
}

void Capsule( DebugDraw& draw, const mat4& world, f32 radius, f32 height, f32 lift, Color color )
{
    const vec3 x = glm::normalize( vec3( world[0] ) ) * radius;
    const vec3 z = glm::normalize( vec3( world[2] ) ) * radius;
    const f32 half = max( height * 0.5f - radius, 0.0f );
    const vec3 low( world * vec4( 0.0f, lift - half, 0.0f, 1.0f ) );
    const vec3 high( world * vec4( 0.0f, lift + half, 0.0f, 1.0f ) );
    Circle( draw, low, x, z, color );
    Circle( draw, high, x, z, color );
    for ( const vec3 side : { x, -x, z, -z } )
        draw.Line( low + side, high + side, color );
    draw.Sphere( low, radius, color );
    draw.Sphere( high, radius, color );
}

// How far off the picture a marker's middle may be and still show a part.
constexpr f32 cMarkerMargin = 32.0f;

mat4 ViewProjectionOf( const EditorCamera& editorCamera, vec2 size )
{
    const RenderCamera camera = editorCamera.ToRenderCamera();
    return glm::perspective( camera.mFov, size.x / max( size.y, 1.0f ), camera.mNear, camera.mFar ) *
           glm::inverse( camera.mWorld );
}

mat4 WorldOf( const Scene& scene, Entity entity )
{
    if ( const auto worldMaybe = scene.TryGet<WorldTransform>( entity ) )
        return worldMaybe->mMatrix;
    return ComputeWorldMatrix( scene, entity );
}

// Whether an element of the UI is seen by itself, and is not only a box for
// others: a HUD has such boxes across the whole screen.
bool DrawsItself( const Scene& scene, Entity entity )
{
    if ( const auto imageMaybe = scene.TryGet<UiImage>( entity ); imageMaybe and imageMaybe->mColor.mA > 0.01f )
        return true;
    if ( scene.Has<UiInput>( entity ) )
        return true;
    const auto textMaybe = scene.TryGet<UiText>( entity );
    return textMaybe and textMaybe->mColor.mA > 0.01f and not( textMaybe->mText.empty() and textMaybe->mKey.empty() );
}
}

Decomposed Decompose( const mat4& matrix )
{
    const vec3 x( matrix[0] );
    const vec3 y( matrix[1] );
    const vec3 z( matrix[2] );
    Decomposed made;
    made.mPosition = vec3( matrix[3] );
    made.mScale = vec3( glm::length( x ), glm::length( y ), glm::length( z ) );
    // A mirror is a negative scale on one axis.
    if ( glm::dot( glm::cross( x, y ), z ) < 0.0f )
        made.mScale.x = -made.mScale.x;
    const auto safe = [&]( f32 length ) { return abs( length ) < 1e-6f ? ( length < 0 ? -1e-6f : 1e-6f ) : length; };
    made.mRotation = glm::normalize(
        glm::quat_cast( mat3( x / safe( made.mScale.x ), y / safe( made.mScale.y ), z / safe( made.mScale.z ) ) ) );
    return made;
}

Entity PickTarget( const Scene& scene, const Selection& selection, Entity picked )
{
    const auto linkMaybe = scene.TryGet<PrefabLink>( picked );
    if ( not linkMaybe or not scene.Alive( linkMaybe->mInstance ) )
        return picked;
    const Entity root = linkMaybe->mInstance;
    const Entity active = selection.Active();
    const auto activeLinkMaybe = scene.TryGet<PrefabLink>( active );
    const bool inside = active == root or ( activeLinkMaybe and activeLinkMaybe->mInstance == root );
    return inside ? picked : root;
}

vec3 AnglesNear( const quat& rotation, vec3 previous )
{
    constexpr f32 cTurn = glm::two_pi<f32>();
    const vec3 angles = AnglesOf( rotation );
    // The same turn by Y, X, Z the other way over.
    const vec3 other( glm::pi<f32>() - angles.x, angles.y + glm::pi<f32>(), angles.z + glm::pi<f32>() );
    const auto near = [&]( vec3 triple ) {
        for ( int axis = 0; axis < 3; ++axis )
            triple[axis] -= cTurn * glm::round( ( triple[axis] - previous[axis] ) / cTurn );
        return triple;
    };
    const vec3 first = near( angles );
    const vec3 second = near( other );
    const auto distance = [&]( vec3 triple ) {
        const vec3 apart = glm::abs( triple - previous );
        return apart.x + apart.y + apart.z;
    };
    return distance( second ) < distance( first ) ? second : first;
}

vector<pair<Entity, Decomposed>> MovedTogether( const Scene& scene,
                                                span<const Entity> selected,
                                                Entity active,
                                                const mat4& before,
                                                const mat4& after,
                                                GizmoTool tool )
{
    const mat4 delta = after * glm::inverse( before );
    const auto parentWorld = [&]( Entity entity ) {
        const Entity parent = ParentOf( scene, entity );
        return parent != Entity::Null ? ComputeWorldMatrix( scene, parent ) : mat4( 1.0f );
    };
    const Decomposed activeBefore = Decompose( glm::inverse( parentWorld( active ) ) * before );
    const Decomposed activeAfter = Decompose( glm::inverse( parentWorld( active ) ) * after );
    vector<pair<Entity, Decomposed>> moves;
    for ( const Entity entity : selected )
    {
        if ( not scene.Alive( entity ) or not scene.Has<Transform>( entity ) )
            continue;
        // Under another one selected, it goes with that one.
        if ( ranges::any_of( selected, [&]( Entity other ) {
                 return other != entity and scene.Alive( other ) and IsAncestor( scene, other, entity );
             } ) )
            continue;
        if ( entity == active )
        {
            moves.emplace_back( entity, activeAfter );
            continue;
        }
        Decomposed local =
            Decompose( glm::inverse( parentWorld( entity ) ) * delta * ComputeWorldMatrix( scene, entity ) );
        // A scale is the entity's own, along its own axes: the same share of
        // it as the active one's.
        if ( tool == GizmoTool::Scale )
        {
            const Transform& transform = scene.Get<Transform>( entity );
            local = Decomposed{ .mPosition = transform.mPosition,
                                .mRotation = quat( 1.0f, 0.0f, 0.0f, 0.0f ),
                                .mScale = transform.mScale * activeAfter.mScale / activeBefore.mScale };
        }
        moves.emplace_back( entity, local );
    }
    return moves;
}

vector<Entity> InRectangle( span<const pair<Entity, pair<vec3, vec3>>> boxes,
                            const mat4& viewProjection,
                            vec2 size,
                            vec2 from,
                            vec2 to )
{
    const vec2 low = glm::min( from, to );
    const vec2 high = glm::max( from, to );
    vector<Entity> inside;
    for ( const auto& [entity, box] : boxes )
    {
        // The box's corners on the picture; those behind the eye left out.
        vec2 seenLow( numeric_limits<f32>::max() );
        vec2 seenHigh( -numeric_limits<f32>::max() );
        bool seen = false;
        for ( u32 corner = 0; corner < 8; ++corner )
        {
            const vec3 at( corner & 1 ? box.second.x : box.first.x, corner & 2 ? box.second.y : box.first.y,
                           corner & 4 ? box.second.z : box.first.z );
            const vec4 clip = viewProjection * vec4( at, 1.0f );
            if ( clip.w <= 0.0f )
                continue;
            const vec2 ndc( clip.x / clip.w, clip.y / clip.w );
            const vec2 onPicture( ( ndc.x + 1.0f ) * 0.5f * size.x, ( 1.0f - ndc.y ) * 0.5f * size.y );
            seenLow = glm::min( seenLow, onPicture );
            seenHigh = glm::max( seenHigh, onPicture );
            seen = true;
        }
        if ( seen and seenLow.x <= high.x and seenHigh.x >= low.x and seenLow.y <= high.y and seenHigh.y >= low.y )
            inside.push_back( entity );
    }
    return inside;
}

vector<Marker> MarkersOf( const Scene& scene, const mat4& viewProjection, vec2 size )
{
    vector<pair<f32, Marker>> seen;
    for ( const Entity entity : MarkedEntities( scene ) )
    {
        if ( not InTree( scene, entity ) )
            continue;
        const vec4 clip = viewProjection * vec4( vec3( WorldOf( scene, entity )[3] ), 1.0f );
        if ( clip.w <= 0.0f )
            continue;
        const vec2 at( ( clip.x / clip.w + 1.0f ) * 0.5f * size.x, ( 1.0f - clip.y / clip.w ) * 0.5f * size.y );
        const f32 margin = cMarkerMargin;
        if ( at.x < -margin or at.y < -margin or at.x > size.x + margin or at.y > size.y + margin )
            continue;
        seen.push_back( pair<f32, Marker>{
            clip.w, Marker{ .mEntity = entity, .mIcon = *TryMarkerOf( scene, entity ), .mAt = at } } );
    }
    ranges::stable_sort( seen, []( const auto& a, const auto& b ) { return a.first > b.first; } );
    vector<Marker> markers;
    for ( const auto& [distance, marker] : seen )
        markers.push_back( marker );
    return markers;
}

opt<Entity> TryMarkerAt( span<const Marker> markers, vec2 at, f32 radius )
{
    for ( size_t index = markers.size(); index-- > 0; )
        if ( glm::length( markers[index].mAt - at ) <= radius )
            return markers[index].mEntity;
    return nullopt;
}

vector<DebugLine> FloorGrid( const EditorCamera& camera )
{
    constexpr int cHalf = 50;
    constexpr int cPieces = 20;
    constexpr Color cMinor{ .mR = 0.3f, .mG = 0.3f, .mB = 0.3f, .mA = 1.0f };
    constexpr Color cMajor{ .mR = 0.45f, .mG = 0.45f, .mB = 0.45f, .mA = 1.0f };
    constexpr Color cAxisX{ .mR = 0.75f, .mG = 0.3f, .mB = 0.3f, .mA = 1.0f };
    constexpr Color cAxisZ{ .mR = 0.3f, .mG = 0.4f, .mB = 0.8f, .mA = 1.0f };
    const f32 step = pow( 10.0f, floor( log10( max( camera.mDistance, 1e-3f ) / 5.0f ) ) );
    const vec2 centre( round( camera.mFocus.x / step ) * step, round( camera.mFocus.z / step ) * step );
    const f32 reach = step * static_cast<f32>( cHalf );
    const vec2 focus( camera.mFocus.x, camera.mFocus.z );
    // A line at `at` along the other axis: the axis itself, every tenth, or
    // any other.
    const auto colorOf = [&]( f32 at, const Color& axis ) {
        if ( abs( at ) < step * 0.5f )
            return axis;
        const f32 tens = at / ( step * 10.0f );
        return abs( tens - round( tens ) ) < 1e-3f ? cMajor : cMinor;
    };
    // Each line in pieces, fainter the farther from the focus, gone at the
    // reach: the far lines would flicker as they crowd to the horizon, and
    // the grid would end in an edge.
    vector<DebugLine> lines;
    const auto add = [&]( vec3 from, vec3 to, Color color ) {
        for ( int piece = 0; piece < cPieces; ++piece )
        {
            const vec3 start = glm::mix( from, to, static_cast<f32>( piece ) / cPieces );
            const vec3 end = glm::mix( from, to, static_cast<f32>( piece + 1 ) / cPieces );
            const vec3 middle = ( start + end ) * 0.5f;
            const f32 away = glm::length( vec2( middle.x, middle.z ) - focus ) / reach;
            color.mA = 1.0f - glm::smoothstep( 0.2f, 1.0f, away );
            if ( color.mA > 0.0f )
                lines.push_back( DebugLine{ .mFrom = start, .mTo = end, .mColor = color } );
        }
    };
    for ( int line = -cHalf; line <= cHalf; ++line )
    {
        const f32 x = centre.x + static_cast<f32>( line ) * step;
        const f32 z = centre.y + static_cast<f32>( line ) * step;
        // Along Z at x, the Z axis at x = 0; along X at z, the X axis.
        add( vec3( x, 0.0f, centre.y - reach ), vec3( x, 0.0f, centre.y + reach ), colorOf( x, cAxisZ ) );
        add( vec3( centre.x - reach, 0.0f, z ), vec3( centre.x + reach, 0.0f, z ), colorOf( z, cAxisX ) );
    }
    return lines;
}

Viewport::Viewport( EditorProject& project, Gpu& gpu, Renderer& renderer )
    : mProject( project ),
      mGpu( gpu ),
      mRenderer( renderer )
{
}

void Viewport::Prepare( OptRef<Document> documentMaybe, OptRef<World> worldMaybe )
{
    // A drag of the gizmo ends when the button comes up, the panel shown or
    // not.
    if ( ( mGizmoHeld or mStrokeMaybe ) and not ImGui::IsMouseDown( ImGuiMouseButton_Left ) )
    {
        mGizmoHeld = false;
        mStrokeMaybe.reset();
        if ( documentMaybe and documentMaybe->GetHistory().InGroup() )
            documentMaybe->GetHistory().EndGroup();
    }
    if ( not documentMaybe or not worldMaybe )
        return;
    if ( const auto pickedMaybe = mView.TryPicked() )
        Picked( *documentMaybe, *pickedMaybe );
    Helpers( *documentMaybe, *worldMaybe );
}

void Viewport::Picked( Document& document, Entity entity )
{
    // The pick is of this document, whatever was made active while the GPU
    // answered.
    mProject.GetWorkspace().Activate( document );
    const Scene& scene = document.GetScene();
    const Selection& selection = document.GetSelection();
    const bool goes = std::exchange( mPickGoes, false );
    if ( entity == Entity::Null or not scene.Alive( entity ) or not InTree( scene, entity ) )
    {
        // Gone to nothing, what is selected stays so.
        if ( not mPickToggles and not goes )
            mProject.Run( "selection.clear" );
        return;
    }
    // Going to an instance selected already is to all of it, not to its part.
    const bool selected = ranges::any_of( selection.All(), [&]( Entity one ) {
        return one != scene.Root() and ( one == entity or IsAncestor( scene, one, entity ) );
    } );
    if ( not goes or not selected )
        mProject.Run( mPickToggles ? "selection.toggle" : "selection.set",
                      EntitiesArgs( scene, PickTarget( scene, selection, entity ) ) );
    if ( goes )
        GoToSelection();
}

void Viewport::PickAt( Document& document, vec2 at )
{
    if ( const auto markerMaybe = TryMarkerAt( mMarkers, at, MarkerRadius() ) )
        Picked( document, *markerMaybe );
    else if ( const auto boxMaybe = mUiShown ? TryUiAt( at ) : nullopt )
        Picked( document, boxMaybe->mEntity );
    else
        mView.Pick( ivec2( at / mSize * vec2( mPicture.Size() ) ) );
}

void Viewport::Icons( const Scene& scene, DebugDraw& draw, vec3 eye )
{
    const auto axes = [&]( Entity entity ) {
        const mat4 matrix = WorldOf( scene, entity );
        return tuple<vec3, vec3, vec3, vec3>( vec3( matrix[3] ), glm::normalize( vec3( matrix[0] ) ),
                                              glm::normalize( vec3( matrix[1] ) ),
                                              glm::normalize( -vec3( matrix[2] ) ) );
    };
    // A light: a star of three crossed lines, a sun's with its arrow.
    const auto star = [&]( Entity entity, bool arrow ) {
        if ( not InTree( scene, entity ) )
            return;
        const auto [position, x, y, forward] = axes( entity );
        // Marked by its icon, a light keeps the arrow alone.
        if ( not TryMarkerOf( scene, entity ) )
            for ( const vec3 axis : { x, y, forward } )
                draw.Line( position - axis * cIconSize, position + axis * cIconSize, cIcon );
        if ( arrow )
            draw.Line( position, position + forward * cIconSize * 3.0f, cIcon );
    };
    for ( const Entity entity : scene.EntitiesWith<DirectionalLight>() )
        star( entity, true );
    for ( const Entity entity : scene.EntitiesWith<PointLight>() )
        star( entity, false );
    for ( const Entity entity : scene.EntitiesWith<SpotLight>() )
        star( entity, true );
    // A camera: a small pyramid looking where it looks.
    for ( const Entity entity : scene.EntitiesWith<Camera>() )
    {
        if ( not InTree( scene, entity ) )
            continue;
        const auto [position, x, y, forward] = axes( entity );
        // Looked through - the view started where it is -, it would fill it.
        if ( glm::length( position - eye ) < cIconSize * 4.0f )
            continue;
        const vec3 centre = position + forward * cIconSize * 2.0f;
        const array<vec3, 4> corners{ centre + ( -x - y ) * cIconSize, centre + ( x - y ) * cIconSize,
                                      centre + ( x + y ) * cIconSize, centre + ( -x + y ) * cIconSize };
        for ( size_t at = 0; at < 4; ++at )
        {
            draw.Line( position, corners[at], cIcon );
            draw.Line( corners[at], corners[( at + 1 ) % 4], cIcon );
        }
    }
}

void Viewport::Helpers( Document& document, World& world )
{
    const Scene& scene = document.GetScene();
    const vector<Entity> selected = document.GetSelection().All();
    DebugDraw& draw = world.Get<DebugDraw>();
    mBoxes.clear();
    mAllBoxes.clear();
    vector<Entity> outlined;
    // The models of what is selected and of what is under it, as the last
    // frame drew them.
    for ( const RenderItem& item : world.Get<RenderScene>().mItems )
    {
        const auto modelMaybe = item.mModel.TryGet();
        if ( not modelMaybe or not scene.Alive( item.mEntity ) )
            continue;
        mAllBoxes.emplace_back( item.mEntity, BoundsOf( item.mWorld, modelMaybe->mMin, modelMaybe->mMax ) );
        const bool shown = ranges::any_of( selected, [&]( Entity entity ) {
            return entity == item.mEntity or IsAncestor( scene, entity, item.mEntity );
        } );
        if ( not shown )
            continue;
        outlined.push_back( item.mEntity );
        mBoxes.emplace_back( item.mEntity, BoundsOf( item.mWorld, modelMaybe->mMin, modelMaybe->mMax ) );
    }

    if ( mGo == GoState::Asked )
        mGo = GoState::Ready;

    mView.SetOutlined( std::move( outlined ), SelectedColor(), 3.0f );

    // The screen UI's elements where they were laid out over the picture.
    mUiBoxes.clear();
    if ( mUi )
    {
        const UiWorld& ui = world.Get<UiWorld>();
        for ( const Entity entity : scene.EntitiesWith<UiRect>() )
        {
            if ( not InTree( scene, entity ) )
                continue;
            Entity canvas = entity;
            while ( canvas != Entity::Null and not scene.Has<UiCanvas>( canvas ) )
                canvas = ParentOf( scene, canvas );
            if ( canvas == Entity::Null or scene.Get<UiCanvas>( canvas ).mWorld )
                continue;
            // Laid out in the canvas's pixels, its height the picture's.
            const f32 toPicture = mSize.y / max( scene.Get<UiCanvas>( canvas ).mHeight, 1.0f );
            if ( const auto boxMaybe = ui.TryBox( entity ) )
                mUiBoxes.push_back( UiBoxShown{ .mEntity = entity,
                                                .mMin = boxMaybe->mMin * toPicture,
                                                .mMax = boxMaybe->mMax * toPicture,
                                                .mToCanvas = 1.0f / toPicture,
                                                .mDraws = DrawsItself( scene, entity ) } );
        }
    }

    // Every light and camera, selected or not, marked where it is - they
    // have no model to be seen by -; not in a game, which shows itself.
    if ( not document.IsPlayed() )
        Icons( scene, draw, mEye );

    const f32 aspect = mPicture ? static_cast<f32>( mPicture.Size().x ) / static_cast<f32>( mPicture.Size().y ) : 1.0f;
    for ( const Entity entity : selected )
    {
        if ( not scene.Alive( entity ) )
            continue;
        const mat4 matrix = WorldOf( scene, entity );
        const vec3 position( matrix[3] );
        const vec3 scale( glm::length( vec3( matrix[0] ) ), glm::length( vec3( matrix[1] ) ),
                          glm::length( vec3( matrix[2] ) ) );
        const vec3 forward = glm::normalize( -vec3( matrix[2] ) );
        // The box in the entity's space: the matrix scales it.
        if ( const auto boxMaybe = scene.TryGet<BoxCollider>( entity ) )
            draw.Box( matrix, -boxMaybe->mSize * 0.5f, boxMaybe->mSize * 0.5f, cCollider );
        if ( const auto zoneMaybe = scene.TryGet<SkyZone>( entity ) )
            draw.Box( matrix, -zoneMaybe->mSize * 0.5f, zoneMaybe->mSize * 0.5f, cLight );
        if ( const auto echoMaybe = scene.TryGet<EchoZone>( entity ) )
            draw.Box( matrix, -echoMaybe->mSize * 0.5f, echoMaybe->mSize * 0.5f, cEcho );
        if ( const auto waterMaybe = scene.TryGet<Water>( entity ) )
        {
            const vec3 half( waterMaybe->mWidth * 0.5f, 0.0f, waterMaybe->mLength * 0.5f );
            draw.Box( matrix, -half, half, cWater );
        }
        // Its box, and the way it is laid.
        if ( const auto decalMaybe = scene.TryGet<Decal>( entity ) )
        {
            const vec3 half = decalMaybe->mSize * 0.5f;
            draw.Box( matrix, -half, half, cDecal );
            const vec3 from( matrix * vec4( 0.0f, 0.0f, half.z, 1.0f ) );
            const vec3 tip( matrix * vec4( 0.0f, 0.0f, -half.z, 1.0f ) );
            const vec3 side = glm::normalize( vec3( matrix[0] ) ) * glm::length( tip - from ) * 0.15f;
            const vec3 back = ( from - tip ) * 0.25f;
            draw.Line( from, tip, cDecal );
            draw.Line( tip, tip + back + side, cDecal );
            draw.Line( tip, tip + back - side, cDecal );
        }
        if ( const auto sphereMaybe = scene.TryGet<SphereCollider>( entity ) )
            draw.Sphere( position, sphereMaybe->mRadius * max( scale.x, max( scale.y, scale.z ) ), cCollider );
        if ( const auto capsuleMaybe = scene.TryGet<CapsuleCollider>( entity ) )
            Capsule( draw, matrix, capsuleMaybe->mRadius * max( scale.x, scale.z ), capsuleMaybe->mHeight * scale.y,
                     0.0f, cCollider );
        // A character stands on the bottom of its capsule.
        if ( const auto characterMaybe = scene.TryGet<CharacterController>( entity ) )
            Capsule( draw, matrix, characterMaybe->mRadius, characterMaybe->mHeight, characterMaybe->mHeight * 0.5f,
                     cCollider );
        // The ground found, a little over it to be seen; made again as the
        // level under it is edited.
        const vec3 over( 0.0f, 0.05f, 0.0f );
        if ( const auto navmeshMaybe = scene.TryGet<Navmesh>( entity ) )
        {
            const vec3 half = navmeshMaybe->mSize * scale * 0.5f;
            draw.Box( position - half, position + half, cGround );
            for ( const NavEdge& edge : world.Get<NavigationWorld>().EdgesOf( entity ) )
                draw.Line( edge.mFrom + over, edge.mTo + over, edge.mBorder ? cGroundEnd : cGround );
        }
        if ( scene.Has<NavAgent>( entity ) )
        {
            const vector<vec3> way = world.Get<NavigationWorld>().WayOf( entity );
            for ( size_t corner = 1; corner < way.size(); ++corner )
                draw.Line( way[corner - 1] + over, way[corner] + over, cWay );
            if ( not way.empty() )
                draw.Sphere( way.back(), 0.15f, cWay );
        }
        if ( const auto jointMaybe = scene.TryGet<Joint>( entity ) )
            JointLines( scene, draw, entity, matrix, *jointMaybe );
        if ( const auto pointMaybe = scene.TryGet<PointLight>( entity ) )
            draw.Sphere( position, pointMaybe->mRange, cLight );
        if ( const auto spotMaybe = scene.TryGet<SpotLight>( entity ) )
        {
            const vec3 centre = position + forward * spotMaybe->mRange;
            const f32 radius = spotMaybe->mRange * tan( spotMaybe->mOuterAngle );
            const vec3 u = glm::normalize( vec3( matrix[0] ) ) * radius;
            const vec3 v = glm::normalize( vec3( matrix[1] ) ) * radius;
            Circle( draw, centre, u, v, cLight );
            for ( const vec3 side : { u, -u, v, -v } )
                draw.Line( position, centre + side, cLight );
        }
        // The way it blows over the ground, whatever way it looks.
        if ( scene.Has<Wind>( entity ) )
        {
            const vec2 along( forward.x, forward.z );
            if ( glm::length( along ) > 1e-4f )
            {
                const vec3 way = glm::normalize( vec3( along.x, 0.0f, along.y ) );
                const vec3 across( -way.z, 0.0f, way.x );
                for ( const f32 beside : { -0.6f, 0.0f, 0.6f } )
                {
                    const vec3 from = position + across * beside;
                    const vec3 tip = from + way * 2.5f;
                    draw.Line( from, tip, cWind );
                    draw.Line( tip, tip - way * 0.4f + across * 0.2f, cWind );
                    draw.Line( tip, tip - way * 0.4f - across * 0.2f, cWind );
                }
            }
        }
        if ( scene.Has<DirectionalLight>( entity ) )
        {
            const vec3 tip = position + forward * 2.0f;
            const vec3 side = glm::normalize( vec3( matrix[0] ) ) * 0.25f;
            draw.Line( position, tip, cLight );
            draw.Line( tip, tip - forward * 0.4f + side, cLight );
            draw.Line( tip, tip - forward * 0.4f - side, cLight );
        }
        if ( const auto cameraMaybe = scene.TryGet<Camera>( entity ) )
        {
            // Its view out to ten meters, or its far plane if nearer.
            const vec3 x = glm::normalize( vec3( matrix[0] ) );
            const vec3 y = glm::normalize( vec3( matrix[1] ) );
            array<vec3, 8> corners{};
            const array<f32, 2> distances{ cameraMaybe->mNear, min( cameraMaybe->mFar, 10.0f ) };
            for ( size_t plane = 0; plane < 2; ++plane )
            {
                const f32 halfHeight = distances[plane] * tan( cameraMaybe->mFov * 0.5f );
                const f32 halfWidth = halfHeight * aspect;
                const vec3 centre = position + forward * distances[plane];
                corners[plane * 4 + 0] = centre - x * halfWidth - y * halfHeight;
                corners[plane * 4 + 1] = centre + x * halfWidth - y * halfHeight;
                corners[plane * 4 + 2] = centre + x * halfWidth + y * halfHeight;
                corners[plane * 4 + 3] = centre - x * halfWidth + y * halfHeight;
            }
            for ( size_t at = 0; at < 4; ++at )
            {
                draw.Line( corners[at], corners[( at + 1 ) % 4], cCamera );
                draw.Line( corners[4 + at], corners[4 + ( at + 1 ) % 4], cCamera );
                draw.Line( corners[at], corners[4 + at], cCamera );
            }
        }
    }
}

void Viewport::Show( OptRef<Document> documentMaybe, EditorCamera& camera )
{
    // The platform's moves since the last frame: they turn the camera, on
    // through a held cursor, where ImGui's mouse stands still.
    const ImVec2 scale = ImGui::GetIO().DisplayFramebufferScale;
    const vec2 moved = mMouseMoved * vec2( scale.x, scale.y );
    mMouseMoved = vec2( 0.0f );
    const ImVec2 area = ImGui::GetContentRegionAvail();
    if ( area.x < 1 or area.y < 1 )
    {
        StopSteering();
        return;
    }
    // Shown beside a data document's window, the scene is the active
    // document again once it is turned to: a click, a drop, a key.
    if ( documentMaybe and ClickedInWindow() )
        mProject.GetWorkspace().Activate( *documentMaybe );
    camera.mFov = mCamera.mFov;
    mEye = camera.Position();
    const ivec2 pixels( static_cast<i32>( area.x * scale.x + 0.5f ), static_cast<i32>( area.y * scale.y + 0.5f ) );
    if ( not mPicture or mPicture.Size() != pixels )
        mPicture =
            GpuTexture( mGpu, GpuTextureOptions{ .mSize = pixels,
                                                 .mMips = 1,
                                                 .mFormat = WGPUTextureFormat_RGBA8UnormSrgb,
                                                 .mUsage = WGPUTextureUsage_RenderAttachment |
                                                           WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopySrc,
                                                 .mLabel = "viewport" } );

    // The picture under a button that takes every mouse button, so a drag
    // that starts on it stays its own wherever the mouse goes - but not over
    // the gizmo, which only starts a drag where no widget is under the mouse,
    // a disabled one too: there the space is kept and nothing hovers.
    const ImVec2 corner = ImGui::GetCursorScreenPos();
    mCorner = vec2( corner.x, corner.y );
    mSize = vec2( area.x, area.y );
    mGamePlayed = documentMaybe and documentMaybe->IsPlayed();
    // A game is seen through its camera, or looked around in with the
    // editor's - picked in, moved - as a scene is.
    mPlayed = mGamePlayed and not mFreeCamera;
    if ( mPlayed )
    {
        // The game's: a click gives the game the input; nothing here is
        // picked or moved.
        StopSteering();
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "picture", area,
                                ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                                    ImGuiButtonFlags_MouseButtonMiddle );
        ImGui::GetWindowDrawList()->AddImage( ImGuiRenderer::TextureId( mPicture.View() ), corner,
                                              ImVec2( corner.x + area.x, corner.y + area.y ) );
        mGridShown = false;
        const char* label = "Free Camera";
        ImGui::SetCursorScreenPos( ImVec2( corner.x + area.x - ImGui::CalcTextSize( label ).x - 16, corner.y + 6 ) );
        if ( ImGui::SmallButton( label ) )
            mFreeCamera = true;
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip( "Look around the game with the editor's camera, pick in it, move what is picked" );
        return;
    }
    const ImGuiIO& io = ImGui::GetIO();
    // The gizmo takes the left button where it is drawn; with alt, or a
    // button that steers the camera, the mouse is the camera's.
    const bool gizmoShown = std::exchange( mGizmoShown, false );
    if ( gizmoShown and ( ImGuizmo::IsUsing() or ( ImGuizmo::IsOver() and not io.KeyAlt and not Steers() and
                                                   not ImGui::IsMouseDown( ImGuiMouseButton_Right ) and
                                                   not ImGui::IsMouseDown( ImGuiMouseButton_Middle ) ) ) )
        ImGui::Dummy( area );
    else
    {
        ImGui::SetNextItemAllowOverlap();
        ImGui::InvisibleButton( "picture", area,
                                ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight |
                                    ImGuiButtonFlags_MouseButtonMiddle );
    }
    ImGui::GetWindowDrawList()->AddImage( ImGuiRenderer::TextureId( mPicture.View() ), corner,
                                          ImVec2( corner.x + area.x, corner.y + area.y ) );
    if ( documentMaybe and ImGui::BeginDragDropTarget() )
    {
        if ( const ImGuiPayload* payload = ImGui::AcceptDragDropPayload( cAssetPayload ) )
            if ( const auto pathMaybe = AssetPath::TryFrom( string_view( static_cast<const char*>( payload->Data ),
                                                                         static_cast<size_t>( payload->DataSize ) ) ) )
            {
                const vec3 ground = GroundAt( camera, vec2( ImGui::GetIO().MousePos.x, ImGui::GetIO().MousePos.y ),
                                              vec2( corner.x, corner.y ), vec2( area.x, area.y ) );
                mProject.GetWorkspace().Activate( *documentMaybe );
                if ( auto placedMaybe =
                         TryPlaceAsset( mProject, *pathMaybe, EntityPath{ *Text::TryFrom( "/" ) }, ground );
                     not placedMaybe )
                    LogError( "{}", placedMaybe.error() );
            }
        ImGui::EndDragDropTarget();
    }

    if ( documentMaybe )
        Go( *documentMaybe, camera );
    Steer( documentMaybe, camera, moved );
    if ( ImGui::IsItemActive() and ImGui::IsMouseDown( ImGuiMouseButton_Middle ) and not Steers() )
        camera.Pan( vec2( io.MouseDelta.x * scale.x, io.MouseDelta.y * scale.y ), static_cast<f32>( pixels.y ) );
    if ( mFlying and io.MouseWheel != 0 )
        camera.Faster( io.MouseWheel );
    else if ( ImGui::IsItemHovered() and io.MouseWheel != 0 )
    {
        // Toward what is under the mouse.
        const vec2 share = ( vec2( io.MousePos.x, io.MousePos.y ) - mCorner ) / mSize * 2.0f - vec2( 1.0f );
        camera.Zoom( io.MouseWheel * mCamera.mZoomSpeed, vec2( share.x, -share.y ), mSize.x / mSize.y );
    }
    if ( mFlying )
    {
        const string speed = format( "{:.3g} m/s - the wheel sets it, Shift four times as fast", camera.mFlySpeed );
        ImGui::GetWindowDrawList()->AddText( ImVec2( corner.x + 8, corner.y + area.y - ImGui::GetFontSize() - 6 ),
                                             IM_COL32( 255, 255, 255, 220 ), speed.c_str() );
    }

    const auto sculptedMaybe = documentMaybe ? TrySculpted( *documentMaybe ) : nullopt;
    if ( sculptedMaybe )
        Sculpt( *documentMaybe, camera, *sculptedMaybe );

    // A click picks what is drawn under it, the GPU answering a frame or so
    // later; a preview has nothing to pick. With alt it is the camera's.
    if ( documentMaybe and not sculptedMaybe and ImGui::IsItemActivated() and
         ImGui::IsMouseClicked( ImGuiMouseButton_Left ) and not io.KeyAlt )
    {
        // A selected element of the UI placed by left and top is dragged
        // there, one step; anything else is a click or a rectangle.
        const auto boxMaybe = mUiShown ? TryUiAt( vec2( io.MousePos.x, io.MousePos.y ) - mCorner ) : nullopt;
        const auto rectMaybe = boxMaybe ? documentMaybe->GetScene().TryGet<UiRect>( boxMaybe->mEntity ) : nullopt;
        f32 left = 0;
        f32 top = 0;
        const auto number = []( const string& text, f32& into ) {
            return not text.empty() and
                   from_chars( text.data(), text.data() + text.size(), into ).ptr == text.data() + text.size();
        };
        if ( rectMaybe and ranges::contains( documentMaybe->GetSelection().All(), boxMaybe->mEntity ) and
             rectMaybe->mPosition == "absolute"_n and number( rectMaybe->mLeft, left ) and
             number( rectMaybe->mTop, top ) )
        {
            documentMaybe->GetHistory().BeginGroup( "Move UI" );
            mUiDragMaybe = UiDragging{ .mEntity = boxMaybe->mEntity,
                                       .mFrom = vec2( io.MousePos.x, io.MousePos.y ),
                                       .mLeft = left,
                                       .mTop = top,
                                       .mToCanvas = boxMaybe->mToCanvas };
        }
        else
        {
            mPressedAt = vec2( io.MousePos.x, io.MousePos.y );
            mPickToggles = io.KeyCtrl;
        }
    }
    if ( documentMaybe )
        UiDrag( *documentMaybe );
    if ( mPressedAt and ImGui::IsMouseDown( ImGuiMouseButton_Left ) and
         glm::length( vec2( io.MousePos.x, io.MousePos.y ) - *mPressedAt ) >= cClickSlop )
    {
        // The rectangle being drawn.
        ImDrawList& draw = *ImGui::GetWindowDrawList();
        draw.AddRectFilled( ImVec2( mPressedAt->x, mPressedAt->y ), io.MousePos, FadedAccent( 0.16f ) );
        draw.AddRect( ImVec2( mPressedAt->x, mPressedAt->y ), io.MousePos, FadedAccent( 0.8f ) );
    }
    if ( mPressedAt and ImGui::IsMouseReleased( ImGuiMouseButton_Left ) )
    {
        const vec2 at( io.MousePos.x, io.MousePos.y );
        if ( glm::length( at - *mPressedAt ) < cClickSlop )
        {
            mPickGoes = false;
            if ( documentMaybe )
                PickAt( *documentMaybe, at - mCorner );
        }
        else if ( documentMaybe )
            Rectangle( *documentMaybe, camera, *mPressedAt - mCorner, at - mCorner );
        mPressedAt.reset();
    }

    mGridShown = mGrid and documentMaybe;
    mUiShown = mUi and documentMaybe;
    // The selected UI elements outlined where they lie.
    if ( mUiShown )
        for ( const UiBoxShown& box : mUiBoxes )
            if ( ranges::contains( documentMaybe->GetSelection().All(), box.mEntity ) )
                ImGui::GetWindowDrawList()->AddRect( ImVec2( corner.x + box.mMin.x, corner.y + box.mMin.y ),
                                                     ImVec2( corner.x + box.mMax.x, corner.y + box.mMax.y ),
                                                     EditorColor::AccentU32(), 0.0f, 0, 2.0f );
    if ( documentMaybe )
        Markers( *documentMaybe, camera );
    else
        mMarkers.clear();
    if ( documentMaybe )
    {
        // The tools over the picture's corner, the last widgets of the panel.
        ImGui::SetCursorScreenPos( ImVec2( corner.x + 6, corner.y + 6 ) );
        const Entity active = documentMaybe->GetSelection().Active();
        Tools( active != Entity::Null and documentMaybe->GetScene().Alive( active ) and
               documentMaybe->GetScene().Has<Terrain>( active ) );
        if ( ImGui::IsWindowHovered() )
            Keys( *documentMaybe );
        if ( sculptedMaybe )
        {
            ImGui::SetCursorScreenPos( ImVec2( corner.x + 6, corner.y + 10 + ImGui::GetTextLineHeightWithSpacing() ) );
            SculptTools( *documentMaybe, *sculptedMaybe );
        }
        else
            Gizmo( *documentMaybe, camera, vec2( corner.x, corner.y ), vec2( area.x, area.y ) );
    }
}

pair<vec3, vec3> Viewport::RayAt( const EditorCamera& editorCamera, vec2 mouse, vec2 corner, vec2 size )
{
    const RenderCamera camera = editorCamera.ToRenderCamera();
    const f32 spread = tan( camera.mFov * 0.5f );
    const vec2 share = ( mouse - corner ) / size * 2.0f - vec2( 1.0f );
    const vec3 along( share.x * spread * size.x / size.y, -share.y * spread, -1.0f );
    return pair<vec3, vec3>( vec3( camera.mWorld[3] ), glm::normalize( mat3( camera.mWorld ) * along ) );
}

vec3 Viewport::GroundAt( const EditorCamera& editorCamera, vec2 mouse, vec2 corner, vec2 size )
{
    const auto [origin, direction] = RayAt( editorCamera, mouse, corner, size );
    if ( direction.y >= -1e-4f )
        return editorCamera.mFocus;
    return origin + direction * ( -origin.y / direction.y );
}

void Viewport::Tools( bool terrain )
{
    const auto tool = [&]( const char* label, GizmoTool which, const char* keys ) {
        const bool on = mTool == which;
        if ( on )
            ImGui::PushStyleColor( ImGuiCol_Button, EditorColor::On() );
        if ( ImGui::SmallButton( label ) )
            mTool = which;
        if ( on )
            ImGui::PopStyleColor();
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip( "%s", keys );
        ImGui::SameLine();
    };
    tool( "Move", GizmoTool::Move, "W" );
    tool( "Turn", GizmoTool::Turn, "E" );
    tool( "Scale", GizmoTool::Scale, "R" );
    if ( ImGui::SmallButton( mLocal ? "Local" : "World" ) )
        mLocal = not mLocal;
    if ( ImGui::IsItemHovered() )
        ImGui::SetTooltip( "X: the entity's own axes or the world's" );
    ImGui::SameLine();
    const auto toggle = [&]( const char* label, bool& on, const char* tip ) {
        const bool was = on;
        if ( was )
            ImGui::PushStyleColor( ImGuiCol_Button, EditorColor::On() );
        if ( ImGui::SmallButton( label ) )
            on = not on;
        if ( was )
            ImGui::PopStyleColor();
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip( "%s", tip );
    };
    toggle( "Grid", mGrid, "The floor's grid" );
    ImGui::SameLine();
    toggle( "UI", mUi, "The scene's UI: its screen canvases over the picture, as the game shows them" );
    if ( const vector<Localization::Language> languages = mProject.GetLocalization().Languages();
         not languages.empty() )
    {
        ImGui::SameLine();
        if ( ImGui::SmallButton( mProject.GetLocalization().Current().c_str() ) )
            ImGui::OpenPopup( "language" );
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip( "The language the texts are shown in, here and in a game played" );
        if ( ImGui::BeginPopup( "language" ) )
        {
            for ( const Localization::Language& language : languages )
                if ( ImGui::MenuItem( format( "{}  {}", language.mCode, language.mName ).c_str(), nullptr,
                                      language.mCode == mProject.GetLocalization().Current() ) )
                    if ( const auto setMaybe = mProject.GetPlayerSettings().TrySet( "language", language.mCode );
                         not setMaybe )
                        LogError( "{}", setMaybe.error() );
            ImGui::EndPopup();
        }
    }
    if ( terrain )
    {
        ImGui::SameLine();
        toggle( "Sculpt", mSculpt, "B: shape the terrain with a brush" );
    }
    if ( mGamePlayed )
    {
        ImGui::SameLine();
        if ( ImGui::SmallButton( "Game Camera" ) )
            mFreeCamera = false;
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip( "Back to the game's own camera, the game's input with it" );
    }
}

f32 AmountOf( const SculptBrush& brush, f32 dt )
{
    const f32 strength = clamp( brush.mStrength, 0.0f, 1.0f );
    // A large brush raises a large hill in the time a small one does a small.
    if ( brush.mTool == BrushTool::Raise or brush.mTool == BrushTool::Lower )
        return strength * brush.mRadius * dt;
    return 1.0f - exp( -strength * 12.0f * dt );
}

opt<pair<Entity, AssetId>> Viewport::TrySculpted( const Document& document ) const
{
    const Entity active = document.GetSelection().Active();
    const Scene& scene = document.GetScene();
    if ( not mSculpt or active == Entity::Null or not scene.Alive( active ) )
        return nullopt;
    const auto terrainMaybe = scene.TryGet<Terrain>( active );
    if ( not terrainMaybe or not terrainMaybe->mAsset )
        return nullopt;
    return pair<Entity, AssetId>( active, terrainMaybe->mAsset );
}

void Viewport::Sculpt( Document& document, const EditorCamera& camera, pair<Entity, AssetId> terrain )
{
    const ImGuiIO& io = ImGui::GetIO();
    const bool started =
        ImGui::IsItemActivated() and ImGui::IsMouseClicked( ImGuiMouseButton_Left ) and not io.KeyAlt and not Steers();
    if ( not started and not mStrokeMaybe and ( not ImGui::IsItemHovered() or Steers() ) )
        return;
    const auto openMaybe = mProject.GetWorkspace().GetTerrains().TryOpen( terrain.second );
    if ( not openMaybe )
        return;
    const TerrainAsset& ground = **openMaybe;
    const mat4 world = ComputeWorldMatrix( document.GetScene(), terrain.first );
    const mat4 toGround = glm::inverse( world );
    const auto [origin, direction] = RayAt( camera, vec2( io.MousePos.x, io.MousePos.y ), mCorner, mSize );
    const vec3 from( toGround * vec4( origin, 1.0f ) );
    const vec3 along( toGround * vec4( direction, 0.0f ) );
    const auto hitMaybe = ground.TryHit( from, glm::normalize( along ), camera.ToRenderCamera().mFar );
    if ( not hitMaybe )
        return;
    const vec3 place( world * vec4( *hitMaybe, 1.0f ) );

    // Where it lies, over the ground: its edge, and what it does most to.
    const mat4 toClip = ViewProjectionOf( camera, mSize );
    const f32 scale = max( glm::length( vec3( world[0] ) ), 1e-6f );
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    for ( const f32 share : { 1.0f, 0.5f } )
    {
        constexpr int cSides = 48;
        opt<ImVec2> lastMaybe;
        for ( int side = 0; side <= cSides; ++side )
        {
            const f32 angle = static_cast<f32>( side ) / cSides * 6.2831853f;
            const vec2 at = vec2( hitMaybe->x, hitMaybe->z ) +
                            vec2( cos( angle ), sin( angle ) ) * ( mBrush.mRadius / scale * share );
            const vec4 clip =
                toClip * world * vec4( at.x, ground.TryHeightAt( at ).value_or( hitMaybe->y ), at.y, 1.0f );
            if ( clip.w <= 0.0f )
            {
                lastMaybe.reset();
                continue;
            }
            const ImVec2 on( mCorner.x + ( clip.x / clip.w * 0.5f + 0.5f ) * mSize.x,
                             mCorner.y + ( 0.5f - clip.y / clip.w * 0.5f ) * mSize.y );
            if ( lastMaybe )
                draw.AddLine( *lastMaybe, on, FadedAccent( share ), 2.0f );
            lastMaybe = on;
        }
    }

    if ( started )
    {
        mProject.GetWorkspace().Activate( document );
        document.GetHistory().BeginGroup( "Terrain Brush" );
        mStrokeMaybe = place.y;
    }
    if ( not mStrokeMaybe or not ImGui::IsMouseDown( ImGuiMouseButton_Left ) )
        return;
    SculptBrush brush = mBrush;
    if ( io.KeyCtrl and brush.mTool == BrushTool::Raise )
        brush.mTool = BrushTool::Lower;
    else if ( io.KeyCtrl and brush.mTool == BrushTool::Lower )
        brush.mTool = BrushTool::Raise;
    const auto field = []( const char* name, Value value ) {
        return ValueField{ .mName = *Name::TryFrom( name ), .mValue = std::move( value ) };
    };
    mProject.Run(
        "terrain.brush",
        Value::Record{ field( "entity", Value( PathOf( document.GetScene(), terrain.first ) ) ),
                       field( "tool", Value( *Name::TryFrom( BrushName( brush.mTool ) ) ) ),
                       field( "place", Value( vec3( place.x, *mStrokeMaybe, place.z ) ) ),
                       field( "radius", Value( static_cast<f64>( brush.mRadius ) ) ),
                       field( "amount", Value( static_cast<f64>( AmountOf( brush, min( io.DeltaTime, 0.1f ) ) ) ) ),
                       field( "layer", Value( static_cast<f64>( brush.mLayer + 1 ) ) ) } );
}

void Viewport::SculptTools( Document& document, pair<Entity, AssetId> terrain )
{
    const auto choice = []( const char* label, bool on, const char* tip ) {
        if ( on )
            ImGui::PushStyleColor( ImGuiCol_Button, EditorColor::On() );
        const bool pressed = ImGui::SmallButton( label );
        if ( on )
            ImGui::PopStyleColor();
        if ( ImGui::IsItemHovered() )
            ImGui::SetTooltip( "%s", tip );
        ImGui::SameLine();
        return pressed;
    };
    const auto tool = [&]( const char* label, BrushTool which, const char* tip ) {
        if ( choice( label, mBrush.mTool == which, tip ) )
            mBrush.mTool = which;
    };
    tool( "Raise", BrushTool::Raise, "Pull the ground up; with ctrl, down" );
    tool( "Lower", BrushTool::Lower, "Push the ground down; with ctrl, up" );
    tool( "Smooth", BrushTool::Smooth, "Take the edges off" );
    tool( "Flatten", BrushTool::Flatten, "Bring the ground to the height the stroke began at" );
    tool( "Paint", BrushTool::Paint, "Cover the ground with a layer: a material of terrain.layers" );
    const f32 width = ImGui::GetFontSize() * 7.0f;
    ImGui::SetNextItemWidth( width );
    ImGui::SliderFloat( "##radius", &mBrush.mRadius, 0.5f, 100.0f, "size %.1f m", ImGuiSliderFlags_Logarithmic );
    if ( ImGui::IsItemHovered() )
        ImGui::SetTooltip( "Meters from the brush's middle to its edge: [ and ]" );
    ImGui::SameLine();
    ImGui::SetNextItemWidth( width );
    ImGui::SliderFloat( "##strength", &mBrush.mStrength, 0.01f, 1.0f, "strength %.2f" );
    ImGui::SameLine();

    // The layers by their materials' names, those not chosen by number.
    const Terrain& component = document.GetScene().Get<Terrain>( terrain.first );
    const auto layerName = [&]( u32 layer ) {
        const auto pathMaybe =
            layer < component.mLayers.size() ? mProject.GetCatalog().TryPathOf( component.mLayers[layer] ) : nullopt;
        if ( not pathMaybe )
            return format( "{}", layer + 1 );
        string_view stem = pathMaybe->View();
        stem = stem.substr( stem.rfind( '/' ) + 1 );
        return format( "{} {}", layer + 1, stem.substr( 0, stem.find( '.' ) ) );
    };
    if ( mBrush.mTool == BrushTool::Paint )
        for ( u32 layer = 0; layer < cTerrainLayers; ++layer )
            if ( choice( format( "{}##layer", layerName( layer ) ).c_str(), mBrush.mLayer == layer,
                         "What the brush covers the ground with" ) )
                mBrush.mLayer = layer;

    const auto run = [&]( string_view id, Json::Object args ) {
        args.push_back( Json::Member{ .mKey = "entity",
                                      .mValue = Json( PathOf( document.GetScene(), terrain.first ).mPath.String() ) } );
        mProject.GetWorkspace().Activate( document );
        mProject.Run( id, Json( std::move( args ) ) );
    };
    const auto number = []( const char* name, f64 value ) {
        return Json::Member{ .mKey = name, .mValue = Json( value ) };
    };
    if ( ImGui::SmallButton( "Hills..." ) )
        ImGui::OpenPopup( "hills" );
    if ( ImGui::IsItemHovered() )
        ImGui::SetTooltip( "Hills all over it, in place of what it has" );
    if ( ImGui::BeginPopup( "hills" ) )
    {
        ImGui::DragFloat( "height, m", &mHills.mHeight, 0.5f, 0.0f, 1000.0f, "%.1f" );
        ImGui::DragFloat( "size, m", &mHills.mSize, 1.0f, 1.0f, 5000.0f, "%.0f" );
        ImGui::SliderFloat( "roughness", &mHills.mRoughness, 0.0f, 1.0f );
        ImGui::DragInt( "seed", &mHills.mSeed );
        if ( ImGui::Button( "Make" ) )
            run( "terrain.hills", { number( "height", mHills.mHeight ), number( "size", mHills.mSize ),
                                    number( "roughness", mHills.mRoughness ), number( "seed", mHills.mSeed ) } );
        ImGui::EndPopup();
    }
    ImGui::SameLine();
    if ( ImGui::SmallButton( "Slopes..." ) )
        ImGui::OpenPopup( "slopes" );
    if ( ImGui::IsItemHovered() )
        ImGui::SetTooltip( "A layer painted wherever it is steep" );
    if ( ImGui::BeginPopup( "slopes" ) )
    {
        ImGui::SliderFloat( "steeper than", &mSlopeAngle, 0.0f, 89.0f, "%.0f\xC2\xB0" );
        for ( u32 layer = 0; layer < cTerrainLayers; ++layer )
            if ( ImGui::Selectable( format( "Paint {}", layerName( layer ) ).c_str() ) )
                run( "terrain.paint_slopes", { number( "layer", layer + 1 ), number( "angle", mSlopeAngle ) } );
        ImGui::EndPopup();
    }
}

void Viewport::Prefer( const EditorPreferences& preferences )
{
    mCamera = preferences.mCamera;
    mMarkerIcon = preferences.mAppearance.mMarkerIcon;
    // How a viewport starts; its toggles are its own from then on.
    if ( not mPreferred )
    {
        mGrid = preferences.mViewport.mGrid;
        mUi = preferences.mViewport.mUi;
        mPreferred = true;
    }
}

vec2 Viewport::Turned( vec2 moved ) const
{
    return moved * vec2( 1.0f, mCamera.mInvertY ? -1.0f : 1.0f ) * mCamera.mTurnSpeed;
}

f32 Viewport::MarkerRadius() const
{
    return mMarkerIcon * 0.7f * ImGui::GetStyle().FontScaleDpi;
}

void Viewport::Steer( OptRef<Document> documentMaybe, EditorCamera& camera, vec2 moved )
{
    const ImGuiIO& io = ImGui::GetIO();
    const bool active = ImGui::IsItemActive();
    // The right button flies: the mouse turns the view where the camera
    // stands, W, A, S, D move it, Q and E down and up. The first frame's move
    // came before the press.
    const bool flying = active and ImGui::IsMouseDown( ImGuiMouseButton_Right );
    if ( flying and mFlying )
        camera.Look( Turned( moved ) );
    mFlying = flying;
    if ( mFlying )
    {
        const auto axis = []( ImGuiKey plus, ImGuiKey minus ) {
            return ( ImGui::IsKeyDown( plus ) ? 1.0f : 0.0f ) - ( ImGui::IsKeyDown( minus ) ? 1.0f : 0.0f );
        };
        camera.Fly(
            vec3( axis( ImGuiKey_D, ImGuiKey_A ), axis( ImGuiKey_E, ImGuiKey_Q ), axis( ImGuiKey_W, ImGuiKey_S ) ),
            io.DeltaTime, io.KeyShift ? mCamera.mFastFactor : 1.0f );
    }
    // Alt and the left button go round the selection - round the focus when
    // nothing is selected, or that is out of the view -, it staying where it
    // is seen. Pressed and let go where it was, they go to what is there.
    if ( mOrbitPivotMaybe and not( active and ImGui::IsMouseDown( ImGuiMouseButton_Left ) ) )
    {
        mOrbitPivotMaybe.reset();
        const auto pressMaybe = std::exchange( mAltPressMaybe, nullopt );
        if ( pressMaybe and documentMaybe )
        {
            mPickToggles = false;
            mPickGoes = true;
            PickAt( *documentMaybe, *pressMaybe );
        }
    }
    if ( mOrbitPivotMaybe )
    {
        // Until it is a drag the camera stands; then it makes up for that.
        if ( mAltPressMaybe )
            moved = mAltMoved += moved;
        if ( not mAltPressMaybe or glm::length( mAltMoved ) >= cHeldSlop )
        {
            mAltPressMaybe.reset();
            camera.OrbitAbout( Turned( moved ), *mOrbitPivotMaybe );
        }
    }
    else if ( io.KeyAlt and ImGui::IsItemActivated() and ImGui::IsMouseClicked( ImGuiMouseButton_Left ) )
    {
        mOrbitPivotMaybe = camera.mFocus;
        if ( const auto boxMaybe = documentMaybe ? TrySelectionBox( *documentMaybe ) : nullopt )
        {
            const vec3 middle = ( boxMaybe->first + boxMaybe->second ) * 0.5f;
            const vec4 clip = ViewProjectionOf( camera, mSize ) * vec4( middle, 1.0f );
            if ( clip.w > 0.0f and abs( clip.x ) <= clip.w and abs( clip.y ) <= clip.w )
                mOrbitPivotMaybe = middle;
        }
        mAltPressMaybe = vec2( io.MousePos.x, io.MousePos.y ) - mCorner;
        mAltMoved = vec2( 0.0f );
    }
}

void Viewport::Keys( Document& document )
{
    // Flying, the letters move the camera.
    if ( ImGui::GetIO().WantTextInput or ImGui::GetIO().KeyCtrl or Steers() )
        return;
    if ( ImGui::IsKeyPressed( ImGuiKey_W, false ) )
        mTool = GizmoTool::Move;
    if ( ImGui::IsKeyPressed( ImGuiKey_E, false ) )
        mTool = GizmoTool::Turn;
    if ( ImGui::IsKeyPressed( ImGuiKey_R, false ) )
        mTool = GizmoTool::Scale;
    if ( ImGui::IsKeyPressed( ImGuiKey_B, false ) )
        mSculpt = not mSculpt;
    if ( ImGui::IsKeyPressed( ImGuiKey_LeftBracket ) )
        mBrush.mRadius = max( mBrush.mRadius / 1.15f, 0.5f );
    if ( ImGui::IsKeyPressed( ImGuiKey_RightBracket ) )
        mBrush.mRadius = min( mBrush.mRadius * 1.15f, 100.0f );
    if ( ImGui::IsKeyPressed( ImGuiKey_X, false ) )
        mLocal = not mLocal;
    if ( ImGui::IsKeyPressed( ImGuiKey_F, false ) )
        GoToSelection();
    if ( ImGui::IsKeyPressed( ImGuiKey_Delete, false ) )
    {
        mProject.GetWorkspace().Activate( document );
        if ( mProject.GetOperators().TryPoll( mProject.GetWorkspace(), "entity.destroy" ) )
            mProject.Run( "entity.destroy" );
    }
}

opt<pair<vec3, vec3>> Viewport::TrySelectionBox( const Document& document ) const
{
    const Scene& scene = document.GetScene();
    const Entity active = document.GetSelection().Active();
    if ( active == Entity::Null or not scene.Alive( active ) )
        return nullopt;
    vec3 low( numeric_limits<f32>::max() );
    vec3 high( -numeric_limits<f32>::max() );
    if ( mBoxes.empty() )
    {
        // A place alone is seen from a few steps off.
        const auto add = [&]( const auto& self, Entity entity ) -> void {
            if ( scene.Has<Transform>( entity ) )
            {
                const vec3 at( WorldOf( scene, entity )[3] );
                low = glm::min( low, at - cPlaceSize );
                high = glm::max( high, at + cPlaceSize );
            }
            for ( const Entity child : ChildrenOf( scene, entity ) )
                self( self, child );
        };
        for ( const Entity entity : document.GetSelection().All() )
            if ( scene.Alive( entity ) )
                add( add, entity );
        return low.x <= high.x ? opt<pair<vec3, vec3>>( pair<vec3, vec3>( low, high ) ) : nullopt;
    }
    for ( const auto& [entity, box] : mBoxes )
    {
        low = glm::min( low, box.first );
        high = glm::max( high, box.second );
    }
    return pair<vec3, vec3>( low, high );
}

void Viewport::Go( const Document& document, EditorCamera& camera )
{
    if ( mGo == GoState::Ready )
    {
        mGo = GoState::None;
        if ( const auto boxMaybe = TrySelectionBox( document ) )
        {
            EditorCamera there = camera;
            there.Frame( boxMaybe->first, boxMaybe->second );
            mGoingMaybe = Going{ .mFromFocus = camera.mFocus,
                                 .mFromDistance = camera.mDistance,
                                 .mToFocus = there.mFocus,
                                 .mToDistance = there.mDistance,
                                 .mShare = 0,
                                 .mFocus = camera.mFocus,
                                 .mDistance = camera.mDistance };
        }
    }
    if ( not mGoingMaybe )
        return;
    Going& going = *mGoingMaybe;
    // Zoomed, moved aside, flown, another document's: it is theirs.
    if ( Steers() or camera.mFocus != going.mFocus or camera.mDistance != going.mDistance )
    {
        mGoingMaybe.reset();
        return;
    }
    going.mShare = min( going.mShare + ImGui::GetIO().DeltaTime / cGoSeconds, 1.0f );
    const f32 share = glm::smoothstep( 0.0f, 1.0f, going.mShare );
    camera.mFocus = going.mFocus = glm::mix( going.mFromFocus, going.mToFocus, share );
    camera.mDistance = going.mDistance = glm::mix( going.mFromDistance, going.mToDistance, share );
    if ( going.mShare >= 1.0f )
        mGoingMaybe.reset();
}

void Viewport::Gizmo( Document& document, const EditorCamera& editorCamera, vec2 corner, vec2 size )
{
    const Scene& scene = document.GetScene();
    const Entity active = document.GetSelection().Active();
    if ( active == Entity::Null or not scene.Alive( active ) or not scene.Has<Transform>( active ) )
        return;
    mGizmoShown = true;
    ImGuizmo::SetDrawlist();
    ImGuizmo::SetRect( corner.x, corner.y, size.x, size.y );
    ImGuizmo::SetOrthographic( false );
    const RenderCamera camera = editorCamera.ToRenderCamera();
    const mat4 view = glm::inverse( camera.mWorld );
    const mat4 projection = glm::perspective( camera.mFov, size.x / size.y, camera.mNear, camera.mFar );
    mat4 matrix = ComputeWorldMatrix( scene, active );
    const mat4 before = matrix;
    const ImGuizmo::OPERATION operation = mTool == GizmoTool::Move   ? ImGuizmo::TRANSLATE
                                          : mTool == GizmoTool::Turn ? ImGuizmo::ROTATE
                                                                     : ImGuizmo::SCALE;
    // A scale is along the entity's own axes whatever the switch says.
    const ImGuizmo::MODE mode = mLocal or mTool == GizmoTool::Scale ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
    const vec3 snap( mTool == GizmoTool::Move ? 0.25f : mTool == GizmoTool::Turn ? 15.0f : 0.1f );
    const bool moved =
        ImGuizmo::Manipulate( glm::value_ptr( view ), glm::value_ptr( projection ), operation, mode,
                              glm::value_ptr( matrix ), nullptr, ImGui::GetIO().KeyCtrl ? &snap.x : nullptr );
    if ( ImGuizmo::IsUsing() and not mGizmoHeld )
    {
        // However many frames the drag takes, one step.
        document.GetHistory().BeginGroup( mTool == GizmoTool::Move   ? "Move"
                                          : mTool == GizmoTool::Turn ? "Turn"
                                                                     : "Scale" );
        mGizmoHeld = true;
    }
    if ( not moved )
        return;
    // Every one selected goes with the active one; the values worked out
    // before any is set, as a parent's move would change a child's world.
    const vector<pair<Entity, Decomposed>> moves =
        MovedTogether( scene, document.GetSelection().All(), active, before, matrix, mTool );
    for ( const auto& [entity, local] : moves )
    {
        const auto set = [&, target = entity]( const char* path, Value value ) {
            Value::Record args = EntitiesArgs( scene, target );
            args.push_back( ValueField{ .mName = "component"_n, .mValue = Value( "transform"_n ) } );
            args.push_back( ValueField{ .mName = "path"_n, .mValue = Value( *Text::TryFrom( path ) ) } );
            args.push_back( ValueField{ .mName = "value"_n, .mValue = std::move( value ) } );
            mProject.Run( "property.set", args );
        };
        switch ( mTool )
        {
            case GizmoTool::Move: set( "position", Value( local.mPosition ) ); break;
            case GizmoTool::Turn:
                // About the active one: the others go round it.
                if ( entity != active )
                    set( "position", Value( local.mPosition ) );
                set( "rotation", Value( AnglesNear( local.mRotation, scene.Get<Transform>( entity ).mRotation ) ) );
                break;
            case GizmoTool::Scale: set( "scale", Value( local.mScale ) ); break;
        }
    }
}

OptRef<const Viewport::UiBoxShown> Viewport::TryUiAt( vec2 at ) const
{
    // The smallest box around the point.
    OptRef<const UiBoxShown> found;
    f32 area = numeric_limits<f32>::max();
    for ( const UiBoxShown& box : mUiBoxes )
    {
        if ( not box.mDraws or at.x < box.mMin.x or at.y < box.mMin.y or at.x > box.mMax.x or at.y > box.mMax.y )
            continue;
        const vec2 size = box.mMax - box.mMin;
        if ( size.x * size.y < area )
        {
            area = size.x * size.y;
            found = box;
        }
    }
    return found;
}

void Viewport::UiDrag( Document& document )
{
    const ImGuiIO& io = ImGui::GetIO();
    if ( not mUiDragMaybe )
        return;
    const Scene& scene = document.GetScene();
    if ( not ImGui::IsMouseDown( ImGuiMouseButton_Left ) or not scene.Alive( mUiDragMaybe->mEntity ) )
    {
        if ( document.GetHistory().InGroup() )
            document.GetHistory().EndGroup();
        mUiDragMaybe.reset();
        return;
    }
    // In the canvas's pixels, whole ones, as a person writes them.
    const vec2 moved = ( vec2( io.MousePos.x, io.MousePos.y ) - mUiDragMaybe->mFrom ) * mUiDragMaybe->mToCanvas;
    const auto set = [&]( const char* path, f32 value ) {
        Value::Record args = EntitiesArgs( scene, mUiDragMaybe->mEntity );
        args.push_back( ValueField{ .mName = "component"_n, .mValue = Value( "ui_rect"_n ) } );
        args.push_back( ValueField{ .mName = "path"_n, .mValue = Value( *Text::TryFrom( path ) ) } );
        args.push_back(
            ValueField{ .mName = "value"_n, .mValue = Value( *Text::TryFrom( format( "{:.0f}", value ) ) ) } );
        mProject.Run( "property.set", args );
    };
    set( "left", mUiDragMaybe->mLeft + moved.x );
    set( "top", mUiDragMaybe->mTop + moved.y );
}

void Viewport::Rectangle( Document& document, const EditorCamera& editorCamera, vec2 from, vec2 to )
{
    const Scene& scene = document.GetScene();
    const mat4 viewProjection = ViewProjectionOf( editorCamera, mSize );
    // What is drawn and what is marked; an instance of a prefab whole, as a
    // click takes it; each once.
    vector<Entity> found = InRectangle( mAllBoxes, viewProjection, mSize, from, to );
    const vec2 low = glm::min( from, to );
    const vec2 high = glm::max( from, to );
    for ( const Marker& marker : mMarkers )
        if ( marker.mAt.x >= low.x and marker.mAt.y >= low.y and marker.mAt.x <= high.x and marker.mAt.y <= high.y )
            found.push_back( marker.mEntity );
    vector<Entity> taken;
    for ( const Entity entity : found )
    {
        const auto linkMaybe = scene.TryGet<PrefabLink>( entity );
        const Entity target = linkMaybe and scene.Alive( linkMaybe->mInstance ) ? linkMaybe->mInstance : entity;
        if ( not ranges::contains( taken, target ) )
            taken.push_back( target );
    }
    if ( taken.empty() and mPickToggles )
        return;
    Value::List paths;
    for ( const Entity entity : taken )
        paths.push_back( Value( PathOf( scene, entity ) ) );
    mProject.GetWorkspace().Activate( document );
    if ( taken.empty() )
        mProject.Run( "selection.clear" );
    else
        mProject.Run( mPickToggles ? "selection.add" : "selection.set",
                      Value::Record{ ValueField{ .mName = "entities"_n, .mValue = Value( std::move( paths ) ) } } );
}

void Viewport::Markers( const Document& document, const EditorCamera& camera )
{
    const Scene& scene = document.GetScene();
    const Selection& selection = document.GetSelection();
    mMarkers = MarkersOf( scene, ViewProjectionOf( camera, mSize ), mSize );
    const ImGuiIO& io = ImGui::GetIO();
    const vec2 mouse = vec2( io.MousePos.x, io.MousePos.y ) - mCorner;
    const auto hoveredMaybe =
        ImGui::IsWindowHovered() and not Steers() ? TryMarkerAt( mMarkers, mouse, MarkerRadius() ) : nullopt;
    ImDrawList& draw = *ImGui::GetWindowDrawList();
    ImFont& font = *ImGui::GetFont();
    const f32 size = mMarkerIcon * ImGui::GetStyle().FontScaleDpi;
    const f32 radius = MarkerRadius();
    for ( const Marker& marker : mMarkers )
    {
        const bool selected = selection.Has( marker.mEntity );
        const bool hovered = hoveredMaybe == marker.mEntity;
        const ImVec2 centre( mCorner.x + marker.mAt.x, mCorner.y + marker.mAt.y );
        // A dark disc keeps the icon readable over any picture.
        draw.AddCircleFilled( centre, radius, IM_COL32( 24, 25, 28, hovered ? 230 : 180 ) );
        if ( selected )
            draw.AddCircle( centre, radius, EditorColor::AccentU32(), 0, 1.5f );
        const char* begin = marker.mIcon.data();
        const char* end = begin + marker.mIcon.size();
        const ImVec2 extent = font.CalcTextSizeA( size, numeric_limits<f32>::max(), 0.0f, begin, end );
        const ImU32 color = selected  ? EditorColor::AccentU32()
                            : hovered ? IM_COL32( 255, 255, 255, 255 )
                                      : IM_COL32( 220, 223, 228, 230 );
        draw.AddText( &font, size, ImVec2( centre.x - extent.x * 0.5f, centre.y - extent.y * 0.5f ), color, begin,
                      end );
    }
    if ( hoveredMaybe )
        ImGui::SetTooltip( "%s", NameOf( scene, *hoveredMaybe ).String().c_str() );
}

void Viewport::Draw( World& world, const EditorCamera& camera )
{
    if ( not mPicture )
        return;
    RenderScene& scene = world.Get<RenderScene>();
    if ( mPlayed )
    {
        mView.SetOutlined( {}, Color() );
        // Through the game's first camera, as bubble_runner shows it; the
        // editor's while it has none.
        mRenderer.Draw(
            mView, scene, scene.mCameras.empty() ? camera.ToRenderCamera() : scene.mCameras.front(),
            RenderTarget{ .mView = mPicture.View(), .mSize = mPicture.Size(), .mFormat = mPicture.Format() },
            world.Get<UiScene>() );
        return;
    }
    // Among the lines the world gathered, which it gathers anew next frame
    // - unless it is a game held, so they are taken back.
    const size_t gathered = scene.mLines.size();
    if ( mGridShown )
        ranges::copy( FloorGrid( camera ), back_inserter( scene.mLines ) );
    mRenderer.Draw( mView, scene, camera.ToRenderCamera(),
                    RenderTarget{ .mView = mPicture.View(), .mSize = mPicture.Size(), .mFormat = mPicture.Format() },
                    mUiShown ? OptRef<const UiScene>( world.Get<UiScene>() ) : nullopt );
    scene.mLines.resize( gathered );
}
}
