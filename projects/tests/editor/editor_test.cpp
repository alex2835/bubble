// The editor whole, its frames as the window runs them, on the GPU and with
// no window: what crosses its panels - a game stopped in the middle of a
// frame by a key, the menu or the game's tab.
#include "bubble/audio/audio.hpp"
#include "bubble/editor/editor.hpp"
#include "bubble/editor/imgui_backend.hpp"
#include "bubble/editor/play_session.hpp"
#include "bubble/world/game.hpp"
#include "render/gpu_helpers.hpp"
#include <doctest.h>
#include <imgui.h>

using namespace bubble;

namespace
{
constexpr string_view cProject = R"({
  "version": 1,
  "name": "whole",
  "start_level": { "path": "main.scene" },
  "actions": { "jump": [ { "key": "space" } ] }
})";

constexpr string_view cLevel = R"({
  "version": 1,
  "root": { "children": [
    { "name": "eye", "components": { "transform": { "position": [ 0, 1, 5 ] }, "camera": {} } },
    { "name": "crate", "components": { "transform": {} } }
  ] }
})";

struct Whole
{
    hmap<string, string> mFiles{ { "project.bubble", string( cProject ) }, { "main.scene", string( cLevel ) } };
    Scope<AudioDevice> mAudio = AudioDevice::Offline();
    Scope<EditorProject> mProject;
    Scope<Gpu> mGpu = StartGpu();
    Scope<Renderer> mRenderer;
    Preferences mPreferences{ nullopt };
    ImGuiContextScope mContext;
    Scope<Editor> mEditor;

    Whole()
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
        mRenderer = CreateScope<Renderer>( *mGpu, mProject->GetAssets() );
        Editor::SetUpImGui( AppearancePreferences{}, 1.0f );
        ImGui::GetIO().BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
        ImGui::GetIO().DisplaySize = ImVec2( 1280, 720 );
        mEditor = CreateScope<Editor>( *mProject, mPreferences, *mGpu, *mRenderer, []( const OsPath& ) {} );
    }

    ~Whole()
    {
        // The pictures go before the Gpu does.
        mEditor.reset();
        mRenderer.reset();
    }

    void Frame()
    {
        mGpu->Poll();
        mProject->GetApp().GetJobs().RunMainQueue();
        ImGui::GetIO().DeltaTime = 1.0f / 60;
        ImGui::NewFrame();
        mEditor->Frame( 1.0 / 60 );
        ImGui::Render();
        mEditor->Draw();
    }

    void Frames( int count )
    {
        for ( int frame = 0; frame < count; ++frame )
            Frame();
    }
};
}

TEST_CASE( "Ctrl+P stops the game in the middle of the editor's frame, and the frame goes on without it" )
{
    Whole whole;
    whole.Frames( 3 );
    Document& level = *whole.mProject->GetWorkspace().TryActive();
    REQUIRE( whole.mProject->Run( "play.start" ) );
    whole.Frames( 5 );
    REQUIRE( whole.mProject->TryPlaying() );

    // Ctrl+P comes before the viewport, which shows what is there then.
    ImGui::GetIO().AddKeyEvent( ImGuiMod_Ctrl, true );
    ImGui::GetIO().AddKeyEvent( ImGuiKey_P, true );
    whole.Frame();
    ImGui::GetIO().AddKeyEvent( ImGuiKey_P, false );
    ImGui::GetIO().AddKeyEvent( ImGuiMod_Ctrl, false );
    whole.Frames( 3 );
    CHECK_FALSE( whole.mProject->TryPlaying() );
    CHECK( &*whole.mProject->GetWorkspace().TryActive() == &level );
    CHECK_FALSE( level.IsDirty() );

    // And again, from the start.
    REQUIRE( whole.mProject->Run( "play.start" ) );
    whole.Frames( 3 );
    REQUIRE( whole.mProject->Run( "play.stop" ) );
    whole.Frames( 3 );
    CHECK_FALSE( whole.mProject->TryPlaying() );
}

TEST_CASE(
    "While the game has the input the editor's UI goes without its keys, and its mouse while it holds the cursor" )
{
    Whole whole;
    whole.Frames( 3 );
    REQUIRE( whole.mProject->Run( "play.start" ) );
    whole.Frames( 3 );
    Editor& editor = *whole.mEditor;
    // The arrows steer the game, and walk no list of the editor's; the way
    // out - Ctrl+P, Shift+F1 - is the editor's too.
    CHECK( editor.Handle( KeyDown{ .mKey = Key::Down, .mRepeat = false } ) );
    CHECK( editor.Handle( KeyUp{ .mKey = Key::Down } ) );
    CHECK( editor.Handle( TextInput{ .mText = "w" } ) );
    CHECK_FALSE( editor.Handle( KeyDown{ .mKey = Key::LeftCtrl, .mRepeat = false } ) );
    CHECK_FALSE( editor.Handle( KeyDown{ .mKey = Key::P, .mRepeat = false } ) );
    // A mouse that shows still clicks elsewhere to take the input back; one
    // the game holds, hidden, touches nothing of the editor.
    const MouseMove move{ .mPosition = vec2( 100.0f ), .mDelta = vec2( 4.0f, 0.0f ) };
    CHECK_FALSE( editor.Handle( move ) );
    whole.mProject->TryPlaying()->GetWorld().Get<Game>().LockCursor( true );
    CHECK( editor.Handle( move ) );
    CHECK( editor.Handle( MouseDown{ .mButton = MouseButton::Left, .mPosition = vec2( 100.0f ) } ) );

    // Taken back - Shift+F1 -, every key is the editor's again.
    ImGui::GetIO().AddKeyEvent( ImGuiMod_Shift, true );
    ImGui::GetIO().AddKeyEvent( ImGuiKey_F1, true );
    whole.Frame();
    ImGui::GetIO().AddKeyEvent( ImGuiKey_F1, false );
    ImGui::GetIO().AddKeyEvent( ImGuiMod_Shift, false );
    whole.Frames( 2 );
    CHECK_FALSE( editor.Handle( KeyDown{ .mKey = Key::Down, .mRepeat = false } ) );
    CHECK_FALSE( editor.Handle( move ) );
}

TEST_CASE( "Closing the project asks first when something is not saved, and says to close when nothing is" )
{
    {
        Whole whole;
        whole.Frames( 2 );
        whole.mEditor->AskToClose();
        whole.Frame();
        CHECK( whole.mEditor->CloseAsked() );
        CHECK_FALSE( whole.mEditor->QuitAsked() );
    }
    Whole changed;
    changed.Frames( 2 );
    REQUIRE( changed.mProject->Run(
        "entity.rename", Json( Json::Object{ Json::Member{ .mKey = "entity", .mValue = Json( "/crate"s ) },
                                             Json::Member{ .mKey = "name", .mValue = Json( "box"s ) } } ) ) );
    changed.mEditor->AskToClose();
    changed.Frames( 2 );
    // The question is up: nothing closes until it is answered.
    CHECK_FALSE( changed.mEditor->CloseAsked() );
}
