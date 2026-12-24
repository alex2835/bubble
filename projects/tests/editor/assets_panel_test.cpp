// The assets panel and putting assets in a scene: a level opened by a
// double click, a file renamed in place with its .import, a script dragged
// onto the inspector's field, a prefab placed - in ImGui with no window and
// no GPU, the mouse and the keys as its events.
#include "bubble/audio/audio.hpp"
#include "bubble/data/png.hpp"
#include "bubble/editor/assets_panel.hpp"
#include "bubble/editor/editor.hpp"
#include "bubble/editor/editor_icons.hpp"
#include "bubble/editor/editor_style.hpp"
#include "bubble/editor/imgui_backend.hpp"
#include "bubble/editor/inspector.hpp"
#include "bubble/editor/scene_panel.hpp"
#include "bubble/import/import_file.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scene/prefab_link.hpp"
#include "bubble/scripts/script_module.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
constexpr string_view cProject =
    R"({ "version": 1, "name": "assets", "start_level": { "path": "main.scene" }, "actions": {} })";

constexpr string_view cLevel = R"({
  "version": 1,
  "root": {
    "children": [
      {
        "name": "lamp",
        "components": {
          "transform": {},
          "script": { "asset": { "asset": "5c0a1e5c0a1e5c0a1e5c0a1e5c0a1e5c", "path": "glow.luau" } }
        }
      }
    ]
  }
})";

constexpr string_view cScript = R"(local P = props {}

type Self = typeof( P ) & { entity: entity }

function on_update( self: Self, dt: number )
end
)";

constexpr string_view cGlowImport = R"({ "version": 1, "asset": "5c0a1e5c0a1e5c0a1e5c0a1e5c0a1e5c", "settings": {} })";
constexpr string_view cToolImport = R"({ "version": 1, "asset": "7001700170017001700170017001700a", "settings": {} })";

constexpr string_view cDoor = R"({
  "version": 1,
  "next_id": 2,
  "root": { "id": 0, "components": { "transform": {} }, "children": [ { "id": 1, "name": "leaf" } ] }
})";

struct Ui
{
    hmap<string, string> mFiles{ { "project.bubble", string( cProject ) },
                                 { "main.scene", string( cLevel ) },
                                 { "cave.scene", R"({ "version": 1, "root": {} })" },
                                 { "glow.luau", string( cScript ) },
                                 { "glow.luau.import", string( cGlowImport ) },
                                 { "tool.luau", string( cScript ) },
                                 { "tool.luau.import", string( cToolImport ) },
                                 { "door.prefab", string( cDoor ) },
                                 { "hero.anim", R"({ "entry": "idle", "states": { "idle": {} } })" },
                                 { "sky.png", EncodePng( array<u8, 4>{ 90, 160, 255, 255 }, ivec2( 1, 1 ) ) } };
    Scope<AudioDevice> mAudio = AudioDevice::Offline();
    Scope<EditorProject> mProject;
    ImGuiContextScope mContext;
    Scope<AssetsPanel> mAssets;
    Scope<Inspector> mInspector;
    vector<OsPath> mOpened;

    Ui()
    {
        const ProjectFiles files = ProjectFiles::InMemory( mFiles );
        auto projectMaybe =
            EditorProject::TryOpen( files, AssetRegistry::AtOnce( [files]( const AssetId& assetId, string_view kind ) {
                                        return files.TryRead( ImportedPath( assetId, kind ) );
                                    } ),
                                    *mAudio );
        REQUIRE_MESSAGE( projectMaybe, projectMaybe.error() );
        mProject = std::move( *projectMaybe );
        REQUIRE( mProject->TryOpenStartLevel() );
        mAssets = CreateScope<AssetsPanel>( *mProject, [this]( const OsPath& path ) { mOpened.push_back( path ); } );
        mInspector = CreateScope<Inspector>( *mProject );
        Editor::SetUpImGui( AppearancePreferences{}, 1.0f );
        ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        ImGui::GetIO().DisplaySize = ImVec2( 900, 600 );
        Frame();
    }

    Document& GetDocument() { return *mProject->GetWorkspace().TryActive(); }

    void Frame()
    {
        mProject->GetApp().GetJobs().RunMainQueue();
        ImGui::GetIO().DeltaTime = 1.0f / 60;
        ImGui::NewFrame();
        mInspector->Settle();
        ImGui::SetNextWindowPos( ImVec2( 0, 0 ) );
        ImGui::SetNextWindowSize( ImVec2( 450, 600 ) );
        ImGui::Begin( "Assets" );
        mAssets->Show();
        ImGui::End();
        if ( auto pickedMaybe = mAssets->TakePicked() )
            mInspector->Inspect( std::move( *pickedMaybe ) );
        ImGui::SetNextWindowPos( ImVec2( 450, 0 ) );
        ImGui::SetNextWindowSize( ImVec2( 450, 600 ) );
        ImGui::Begin( "Inspector" );
        mInspector->Show();
        ImGui::End();
        ImGui::Render();
    }

    vec2 Row( string_view path )
    {
        const auto whereMaybe = mAssets->TryWhere( path );
        REQUIRE_MESSAGE( whereMaybe, path );
        return *whereMaybe;
    }

    void MoveTo( vec2 at )
    {
        ImGui::GetIO().AddMousePosEvent( at.x, at.y );
        Frame();
    }

    void Button( bool down )
    {
        ImGui::GetIO().AddMouseButtonEvent( 0, down );
        Frame();
    }

    void Click( vec2 at )
    {
        MoveTo( at );
        Button( true );
        Button( false );
    }

    void Press( ImGuiKey key )
    {
        ImGui::GetIO().AddKeyEvent( key, true );
        Frame();
        ImGui::GetIO().AddKeyEvent( key, false );
        Frame();
    }

    void DoubleClick( vec2 at )
    {
        MoveTo( at );
        for ( int click = 0; click < 2; ++click )
        {
            Button( true );
            Button( false );
        }
    }
};
}

TEST_CASE( "The assets panel opens a level at a double click, and hands a script to the system" )
{
    Ui ui;
    ui.DoubleClick( ui.Row( "cave.scene" ) );
    CHECK( ui.GetDocument().TryPath()->View() == "cave.scene" );
    ui.DoubleClick( ui.Row( "glow.luau" ) );
    // A project in memory has no folder for the system to open things in.
    CHECK( ui.mOpened.empty() );
}

TEST_CASE( "The assets panel opens an animation graph at a double click as a document of its own" )
{
    Ui ui;
    ui.DoubleClick( ui.Row( "hero.anim" ) );
    const auto dataMaybe = ui.mProject->GetWorkspace().TryActiveData();
    REQUIRE( dataMaybe );
    CHECK( dataMaybe->GetPath().View() == "hero.anim" );
}

TEST_CASE( "The assets panel renames a file in place with F2, its .import going along" )
{
    Ui ui;
    ui.Click( ui.Row( "tool.luau" ) );
    ui.Press( ImGuiKey_F2 );
    ui.Frame();
    ImGui::GetIO().AddKeyEvent( ImGuiMod_Ctrl, true );
    ui.Press( ImGuiKey_A );
    ImGui::GetIO().AddKeyEvent( ImGuiMod_Ctrl, false );
    ImGui::GetIO().AddInputCharactersUTF8( "hammer.luau" );
    ui.Frame();
    ui.Press( ImGuiKey_Enter );
    CHECK( ui.mFiles.contains( "hammer.luau" ) );
    CHECK( ui.mFiles.contains( "hammer.luau.import" ) );
    CHECK( not ui.mFiles.contains( "tool.luau" ) );
}

TEST_CASE( "A script dragged from the assets panel onto the inspector's field is set there, one step" )
{
    Ui ui;
    REQUIRE( ui.mProject->Run( "selection.set", *Json::TryParse( R"({ "entities": [ "/lamp" ] })" ) ) );
    ui.Frame();
    const auto fieldMaybe = ui.mInspector->TryWhere( "script.asset" );
    REQUIRE( fieldMaybe );
    const vec2 from = ui.Row( "tool.luau" );
    ui.MoveTo( from );
    ui.Button( true );
    for ( int step = 1; step <= 8; ++step )
        ui.MoveTo( from + ( *fieldMaybe - from ) * ( static_cast<f32>( step ) / 8 ) );
    ui.Button( false );
    ui.Frame();
    const Entity lamp = *TryResolve( ui.GetDocument().GetScene(), EntityPath{ *Text::TryFrom( "/lamp" ) } );
    CHECK( ui.GetDocument().GetScene().Get<Script>( lamp ).mAsset.ToString() == "7001700170017001700170017001700a" );
    REQUIRE( ui.mProject->Run( "edit.undo" ) );
    CHECK( ui.GetDocument().GetScene().Get<Script>( lamp ).mAsset.ToString() == "5c0a1e5c0a1e5c0a1e5c0a1e5c0a1e5c" );
}

TEST_CASE( "A prefab placed in a scene is its instance where it was put, one step; a script is no such asset" )
{
    Ui ui;
    Document& document = ui.GetDocument();
    const size_t before = document.GetScene().Count();
    const auto placedMaybe = TryPlaceAsset( *ui.mProject, *AssetPath::TryFrom( "door.prefab" ),
                                            EntityPath{ *Text::TryFrom( "/lamp" ) }, vec3( 1, 0, 2 ) );
    REQUIRE_MESSAGE( placedMaybe, placedMaybe.error() );
    const Scene& scene = document.GetScene();
    const Entity door = document.GetSelection().Active();
    CHECK( PathOf( scene, door ).mPath.String() == "/lamp/door" );
    CHECK( scene.Has<PrefabInstance>( door ) );
    CHECK( scene.Get<Transform>( door ).mPosition == vec3( 1, 0, 2 ) );
    CHECK( ChildrenOf( scene, door ).size() == 1 );
    REQUIRE( ui.mProject->Run( "edit.undo" ) );
    CHECK( scene.Count() == before );

    CHECK( TryPlaceAsset( *ui.mProject, *AssetPath::TryFrom( "glow.luau" ), EntityPath{ *Text::TryFrom( "/" ) } )
               .error() == "glow.luau: a prefab or a model goes into a scene, not this" );
    CHECK( scene.Count() == before );
    CHECK( not document.IsDirty() );
}

TEST_CASE( "A new prefab goes by its entity's name, tidied for a file, numbered when that is taken" )
{
    Ui ui;
    Document& document = ui.GetDocument();
    const auto path = [&]( string_view folder ) {
        return NewPrefabPath( ui.mProject->GetFiles(), document.GetScene(), document.GetSelection().Active(), folder )
            .String();
    };
    REQUIRE( ui.mProject->Run( "entity.create", *Json::TryParse( R"({ "name": "Big: door?" })" ) ) );
    CHECK( path( "props" ) == "props/Big_ door_.prefab" );
    REQUIRE( ui.mProject->Run( "entity.create", *Json::TryParse( R"({ "name": "door" })" ) ) );
    CHECK( path( "" ) == "door_2.prefab" );
}

TEST_CASE( "An entity dropped into the assets panel becomes a prefab in the folder shown, itself its instance" )
{
    Ui ui;
    ui.mAssets->SetFolder( "" );
    REQUIRE( ui.mProject->Run( "selection.set", *Json::TryParse( R"({ "entities": [ "/lamp" ] })" ) ) );
    const Entity lamp = ui.GetDocument().GetSelection().Active();
    // The tree's drag, from a window of the test's own over the inspector's.
    const auto frame = [&] {
        ui.mProject->GetApp().GetJobs().RunMainQueue();
        ImGui::GetIO().DeltaTime = 1.0f / 60;
        ImGui::NewFrame();
        ImGui::SetNextWindowPos( ImVec2( 0, 0 ) );
        ImGui::SetNextWindowSize( ImVec2( 450, 600 ) );
        ImGui::Begin( "Assets" );
        ui.mAssets->Show();
        ImGui::End();
        ImGui::SetNextWindowPos( ImVec2( 450, 0 ) );
        ImGui::SetNextWindowSize( ImVec2( 450, 600 ) );
        ImGui::Begin( "Tree" );
        ImGui::Button( "lamp", ImVec2( 200, 200 ) );
        if ( ImGui::BeginDragDropSource() )
        {
            ImGui::SetDragDropPayload( cEntitiesPayload, &lamp, sizeof( lamp ) );
            ImGui::EndDragDropSource();
        }
        ImGui::End();
        ImGui::Render();
    };
    const auto moveTo = [&]( vec2 at ) {
        ImGui::GetIO().AddMousePosEvent( at.x, at.y );
        frame();
    };
    frame();
    moveTo( vec2( 550, 120 ) );
    ImGui::GetIO().AddMouseButtonEvent( 0, true );
    frame();
    for ( int step = 1; step <= 8; ++step )
        moveTo( vec2( 550 - 20 * step, 120 + 55 * step ) );
    ImGui::GetIO().AddMouseButtonEvent( 0, false );
    frame();
    frame();
    CHECK( ui.mFiles.contains( "lamp.prefab" ) );
    const Scene& scene = ui.GetDocument().GetScene();
    CHECK( scene.Has<PrefabInstance>( *TryResolve( scene, EntityPath{ *Text::TryFrom( "/lamp" ) } ) ) );
}

#ifdef BUBBLE_IMPORT_MODELS
TEST_CASE( "A model placed for the first time brings its file's materials, chosen in its import settings" )
{
    Ui ui;
    ui.mFiles["tile.obj"] = "mtllib tile.mtl\nv 0 0 0\nv 1 0 0\nv 0 1 0\nusemtl clay\nf 1 2 3\n";
    ui.mFiles["tile.mtl"] = "newmtl clay\nKd 1 0.5 0.25\n";
    ui.mProject->Refresh();
    const auto placedMaybe =
        TryPlaceAsset( *ui.mProject, *AssetPath::TryFrom( "tile.obj" ), EntityPath{ *Text::TryFrom( "/" ) } );
    REQUIRE_MESSAGE( placedMaybe, placedMaybe.error() );
    REQUIRE( ui.mFiles.contains( "tile_materials/clay.mat" ) );
    ui.mProject->Refresh();
    // The component chose none: the model has its own.
    const Scene& scene = ui.GetDocument().GetScene();
    const Model& placed = scene.Get<Model>( ui.GetDocument().GetSelection().Active() );
    CHECK( placed.mMaterials.empty() );
    const AssetId clay = *ui.mProject->GetCatalog().TryIdOf( *AssetPath::TryFrom( "tile_materials/clay.mat" ) );
    const auto model = ui.mProject->GetAssets().LoadNow<ModelAsset>( placed.mAsset );
    REQUIRE( model.TryGet() );
    CHECK( model.TryGet()->mMeshes[0].mMaterialId == clay );

    ui.mInspector->Inspect( "tile.obj" );
    ui.Frame();
    CHECK( ui.mInspector->TryWhere( "import.materials.0" ) );
}
#endif

TEST_CASE( "A file picked in the assets panel shows how it imports; a setting changed is written to its .import" )
{
    Ui ui;
    ui.Click( ui.Row( "sky.png" ) );
    ui.Frame();
    const auto srgbMaybe = ui.mInspector->TryWhere( "import.srgb" );
    REQUIRE( srgbMaybe );
    CHECK( ui.mInspector->TryWhere( "import.mips" ) );
    ui.Click( *srgbMaybe );
    const auto fileMaybe = TryParseImportFile( ui.mFiles.at( "sky.png.import" ) );
    REQUIRE( fileMaybe );
    const auto srgbSetMaybe = fileMaybe->mSettings.TryFind( "srgb" );
    REQUIRE( srgbSetMaybe );
    REQUIRE( srgbSetMaybe->TryAs<bool>() );
    CHECK_FALSE( *srgbSetMaybe->TryAs<bool>() );

    // The documents' selection changed, the inspector shows it again.
    REQUIRE( ui.mProject->Run( "selection.set", *Json::TryParse( R"({ "entities": [ "/lamp" ] })" ) ) );
    ui.Frame();
    CHECK( not ui.mInspector->TryWhere( "import.srgb" ) );
}

TEST_CASE( "A folder made in the panel is shown empty and gone into; a new asset goes in it" )
{
    Ui ui;
    CHECK_FALSE( ui.mAssets->MakeFolder( ".hidden" ) );
    CHECK_FALSE( ui.mAssets->MakeFolder( "a/b" ) );
    REQUIRE( ui.mAssets->MakeFolder( "effects" ) );
    ui.Frame();
    CHECK( ui.mAssets->Folder() == "effects" );
    ui.mAssets->SetFolder( "" );
    ui.Frame();
    CHECK( ui.mAssets->TryWhere( "effects/" ) );
    REQUIRE( ui.mProject->Run( "asset.create", *Json::TryParse( R"({ "path": "effects/smoke.mat" })" ) ) );
    CHECK( ui.mFiles.contains( "effects/smoke.mat" ) );
}

TEST_CASE( "A texture's file is shown with its picture, as tiles and as rows, as the editor hands it over" )
{
    Ui ui;
    vector<string> asked;
    ui.mAssets->SetThumbnail( [&]( const AssetPath& path ) -> opt<AssetsPanel::Picture> {
        asked.emplace_back( path.View() );
        return nullopt;
    } );
    ui.Frame();
    CHECK( ranges::contains( asked, "sky.png"s ) );
    asked.clear();
    ui.mAssets->SetView( AssetsView::List );
    ui.Frame();
    CHECK( ranges::contains( asked, "sky.png"s ) );
}

TEST_CASE( "A file is shown by its kind's icon, a plain file's for a kind the panel does not know" )
{
    CHECK( FileIcon( "levels/main.scene", "" ) == Icon::cLevel );
    CHECK( FileIcon( "crate.prefab", "prefab" ) == Icon::cPrefab );
    CHECK( FileIcon( "stone.mat", "material" ) == Icon::cMaterial );
    CHECK( FileIcon( "player.anim", "animation_graph" ) == Icon::cGraph );
    CHECK( FileIcon( "hero.glb", "model" ) == Icon::cBox );
    CHECK( FileIcon( "sky.png", "texture" ) == Icon::cImage );
    CHECK( FileIcon( "step.wav", "sound" ) == Icon::cSound );
    CHECK( FileIcon( "roboto.ttf", "font" ) == Icon::cFont );
    CHECK( FileIcon( "glow.luau", "script" ) == Icon::cScript );
    CHECK( FileIcon( "pulse.wgsl", "shader" ) == Icon::cShader );
    CHECK( FileIcon( "texts/ru.lang", "language" ) == Icon::cLanguage );
    CHECK( FileIcon( "notes.txt", "" ) == Icon::cFile );
}

namespace
{
bool Marked( opt<ImVec4> colorMaybe, ImVec4 wanted )
{
    return colorMaybe and colorMaybe->x == wanted.x and colorMaybe->y == wanted.y and colorMaybe->z == wanted.z;
}
}

TEST_CASE( "Each kind of file is marked with a colour of its own, as Unreal marks its assets; a plain file with none" )
{
    CHECK( Marked( KindColor( "levels/main.scene", "" ), EditorColor::cKindLevel ) );
    CHECK( Marked( KindColor( "crate.prefab", "prefab" ), EditorColor::cKindPrefab ) );
    CHECK( Marked( KindColor( "stone.mat", "material" ), EditorColor::cKindMaterial ) );
    CHECK( Marked( KindColor( "hero.glb", "model" ), EditorColor::cKindModel ) );
    CHECK( Marked( KindColor( "sky.png", "texture" ), EditorColor::cKindTexture ) );
    CHECK( Marked( KindColor( "step.wav", "sound" ), EditorColor::cKindSound ) );
    CHECK( Marked( KindColor( "player.anim", "animation_graph" ), EditorColor::cKindGraph ) );
    CHECK( Marked( KindColor( "glow.luau", "script" ), EditorColor::cKindScript ) );
    CHECK( Marked( KindColor( "pulse.wgsl", "shader" ), EditorColor::cKindShader ) );
    CHECK( Marked( KindColor( "roboto.ttf", "font" ), EditorColor::cKindFont ) );
    CHECK( Marked( KindColor( "texts/ru.lang", "language" ), EditorColor::cKindLanguage ) );
    CHECK_FALSE( KindColor( "notes.txt", "" ) );
    // Told apart at a glance: no two kinds alike.
    const vector<ImVec4> colors{ EditorColor::cKindLevel,    EditorColor::cKindPrefab,  EditorColor::cKindModel,
                                 EditorColor::cKindMaterial, EditorColor::cKindTexture, EditorColor::cKindSound,
                                 EditorColor::cKindGraph,    EditorColor::cKindScript,  EditorColor::cKindShader,
                                 EditorColor::cKindFont,     EditorColor::cKindLanguage };
    for ( size_t a = 0; a < colors.size(); ++a )
        for ( size_t b = a + 1; b < colors.size(); ++b )
            CHECK( std::abs( colors[a].x - colors[b].x ) + std::abs( colors[a].y - colors[b].y ) +
                       std::abs( colors[a].z - colors[b].z ) >
                   0.15f );
}

TEST_CASE( "The tiles' size stays between the smallest and the largest a tile may be" )
{
    Ui ui;
    CHECK( ui.mAssets->View() == AssetsView::Tiles );
    ui.mAssets->SetTileSize( 10.0f );
    CHECK( ui.mAssets->TileSize() == 48.0f );
    ui.mAssets->SetTileSize( 1000.0f );
    CHECK( ui.mAssets->TileSize() == 192.0f );
}
