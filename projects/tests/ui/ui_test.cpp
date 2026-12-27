// The ui module: canvases of entities laid out by flexbox, images and text
// as quads to draw, the pointer, the keyboard and the gamepad on buttons,
// toggles and sliders, scripts hearing them.
#include "bubble/game/player_settings.hpp"
#include "bubble/import/import_cache.hpp"
#include "bubble/import/script_importer.hpp"
#include "bubble/localization/localization.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scripts/script_declarations.hpp"
#include "bubble/scripts/script_module.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/ui/ui.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"
#include "log_watch.hpp"
#include <doctest.h>

using namespace bubble;
using namespace bubble::test;

namespace
{
// A font made by hand: "A" half an em wide, its glyph a whole cell of an
// atlas that is inside everywhere; a space a quarter.
FontAsset HandFont()
{
    FontAsset font{ .mAtlas =
                        TextureAsset{ .mSrgb = false,
                                      .mMips = { TextureMip{
                                          .mWidth = 8, .mHeight = 8, .mPixels = vector<u8>( 8 * 8 * 4, 255 ) } } },
                    .mSize = 32,
                    .mRange = 4,
                    .mAscender = 0.8f,
                    .mDescender = -0.2f,
                    .mLineHeight = 1.0f,
                    .mGlyphs = {},
                    .mKerning = {} };
    font.mGlyphs.push_back( FontGlyph{ .mCodepoint = ' ', .mAdvance = 0.25f } );
    font.mGlyphs.push_back( FontGlyph{ .mCodepoint = 'A',
                                       .mAdvance = 0.5f,
                                       .mPlane = vec4( 0.0f, 0.0f, 0.5f, 0.7f ),
                                       .mAtlas = vec4( 0.0f, 0.0f, 8.0f, 8.0f ) } );
    return font;
}

struct UiFixture
{
    hmap<string, string> mFiles;
    AssetCatalog mCatalog;
    App mApp{ AppOptions{ .mThreads = 1 } };
    AssetRegistry mAssets{ mCatalog, AssetRegistry::AtOnce( [this]( const AssetId& assetId, string_view kind ) {
                               const auto found = mFiles.find( ImportedPath( assetId, kind ).View() );
                               if ( found == mFiles.end() )
                                   return expected<string, string>( unexpected( "no such file"s ) );
                               return expected<string, string>( found->second );
                           } ),
                           mApp.GetJobs() };
    vector<string> mRecorded;

    UiFixture()
    {
        RegisterScriptLoader( mAssets );
        RegisterTextureLoader( mAssets );
        RegisterFontLoader( mAssets );
        mApp.AddModule( TransformModule() );
        mApp.AddModule(
            ScriptModule( mAssets, ScriptModuleOptions{ .mGlobals =
                                                            [this]( LuaState& lua, World& ) {
                                                                lua.Globals()["record"] = [this]( string text ) {
                                                                    mRecorded.push_back( std::move( text ) );
                                                                };
                                                            },
                                                        .mAliases = {},
                                                        .mTimeLimit = 1.0,
                                                        .mProgress = {},
                                                        .mSaves = {},
                                                        .mGameVersion = {} } ) );
        mApp.AddModule( UiModule( mAssets ) );
    }

    AssetId Add( string_view path, string bytes, string_view kind )
    {
        const AssetPath assetPath = *AssetPath::TryFrom( path );
        if ( not mCatalog.TryIdOf( assetPath ) )
            mCatalog.Add( AssetId::Generate(), assetPath );
        const AssetId assetId = *mCatalog.TryIdOf( assetPath );
        mFiles[ImportedPath( assetId, kind ).String()] = std::move( bytes );
        return assetId;
    }

    AssetId Font() { return Add( "fonts/hand.ttf", WriteFontAsset( HandFont() ), cFontKind ); }

    AssetId Image( u32 size )
    {
        return Add( "images/frame.png",
                    WriteTextureAsset( TextureAsset{
                        .mSrgb = true,
                        .mMips = { TextureMip{
                            .mWidth = size, .mHeight = size, .mPixels = vector<u8>( size * size * 4, 255 ) } } } ),
                    cTextureKind );
    }

    AssetId Script( string_view path, string_view source )
    {
        mFiles[string( path )] = string( source );
        const AssetPath assetPath = *AssetPath::TryFrom( path );
        if ( not mCatalog.TryIdOf( assetPath ) )
            mCatalog.Add( AssetId::Generate(), assetPath );
        const AssetId assetId = *mCatalog.TryIdOf( assetPath );
        const auto importedMaybe = TryImportAsset( ProjectFiles::InMemory( mFiles ), ScriptImporter(), assetPath,
                                                   assetId, Json( Json::Object() ) );
        REQUIRE_MESSAGE( importedMaybe, importedMaybe.error() );
        return assetId;
    }

    static Entity Child( Scene& scene, Entity parent, string_view name )
    {
        return CreateChild( scene, parent, *Text::TryFrom( name ) );
    }

    static Entity Canvas( Scene& scene, UiCanvas canvas = {} )
    {
        const Entity entity = Child( scene, scene.Root(), "menu" );
        scene.Add<UiCanvas>( entity, canvas );
        return entity;
    }

    static Entity Box( Scene& scene, Entity parent, string_view name, UiRect rect )
    {
        const Entity entity = Child( scene, parent, name );
        scene.Add<UiRect>( entity, std::move( rect ) );
        return entity;
    }

    // Frames with no time: loads come, the UI is laid out.
    void Frames( World& world, u32 count = 4 )
    {
        for ( u32 frame = 0; frame < count; ++frame )
        {
            mApp.GetJobs().RunMainQueue();
            world.Frame( 0.0 );
        }
    }

    static UiBox BoxOf( World& world, Entity entity )
    {
        const auto boxMaybe = world.Get<UiWorld>().TryBox( entity );
        REQUIRE( boxMaybe );
        return *boxMaybe;
    }

    static UiRect Sized( string_view width, string_view height )
    {
        UiRect rect;
        rect.mWidth = string( width );
        rect.mHeight = string( height );
        return rect;
    }

    // A click of the left button at a point of the screen.
    static bool Click( World& world, vec2 at )
    {
        UiWorld& ui = world.Get<UiWorld>();
        ui.Take( MouseMove{ .mPosition = at, .mDelta = vec2( 0.0f ) } );
        const bool down = ui.Take( MouseDown{ .mButton = MouseButton::Left, .mPosition = at } );
        const bool up = ui.Take( MouseUp{ .mButton = MouseButton::Left, .mPosition = at } );
        return down and up;
    }
};
}

TEST_CASE( "A canvas lays its elements out by flexbox: sizes, shares, rows, growth, padding, pinned corners" )
{
    UiFixture f;
    Scene scene;
    const Entity canvas = UiFixture::Canvas( scene );
    UiRect panelRect = UiFixture::Sized( "50%", "200" );
    panelRect.mPadding = 10;
    panelRect.mDirection = Name::Declare( "row" );
    panelRect.mGap = 20;
    const Entity panel = UiFixture::Box( scene, canvas, "panel", panelRect );
    const Entity fixed = UiFixture::Box( scene, panel, "fixed", UiFixture::Sized( "100", "auto" ) );
    UiRect growing = UiFixture::Sized( "auto", "50" );
    growing.mGrow = 1;
    const Entity grows = UiFixture::Box( scene, panel, "grows", growing );
    UiRect corner = UiFixture::Sized( "40", "30" );
    corner.mPosition = Name::Declare( "absolute" );
    corner.mRight = "0";
    corner.mBottom = "0";
    const Entity pinned = UiFixture::Box( scene, canvas, "pinned", corner );
    World world( f.mApp, std::move( scene ) );
    f.Frames( world );

    // A screen as large as the canvas: its pixels are the screen's.
    CHECK( UiFixture::BoxOf( world, canvas ).mMax == vec2( 1280.0f, 720.0f ) );
    const UiBox panelBox = UiFixture::BoxOf( world, panel );
    CHECK( panelBox.mMin == vec2( 0.0f ) );
    CHECK( panelBox.mMax == vec2( 640.0f, 200.0f ) );
    // In a row inside the padding: the fixed one stretched across, the other
    // taking what is left after the gap.
    CHECK( UiFixture::BoxOf( world, fixed ).mMin == vec2( 10.0f, 10.0f ) );
    CHECK( UiFixture::BoxOf( world, fixed ).mMax == vec2( 110.0f, 190.0f ) );
    CHECK( UiFixture::BoxOf( world, grows ).mMin == vec2( 130.0f, 10.0f ) );
    CHECK( UiFixture::BoxOf( world, grows ).mMax == vec2( 630.0f, 60.0f ) );
    CHECK( UiFixture::BoxOf( world, pinned ).mMin == vec2( 1240.0f, 690.0f ) );

    // A wider screen: the canvas keeps its height and grows across, its
    // pinned corner with it.
    world.Get<UiWorld>().SetScreen( ivec2( 1920, 720 ) );
    f.Frames( world, 1 );
    CHECK( UiFixture::BoxOf( world, canvas ).mMax == vec2( 1920.0f, 720.0f ) );
    CHECK( UiFixture::BoxOf( world, pinned ).mMin == vec2( 1880.0f, 690.0f ) );
    // Half as tall: the canvas scaled, its pixels the same.
    world.Get<UiWorld>().SetScreen( ivec2( 960, 360 ) );
    f.Frames( world, 1 );
    CHECK( UiFixture::BoxOf( world, canvas ).mMax == vec2( 1920.0f, 720.0f ) );

    // Hidden: no box, for it and what is under it.
    world.GetScene().Get<UiRect>( panel ).mVisible = false;
    f.Frames( world, 1 );
    CHECK_FALSE( world.Get<UiWorld>().TryBox( panel ) );
    CHECK_FALSE( world.Get<UiWorld>().TryBox( fixed ) );
}

TEST_CASE( "Images and text are quads to draw: tinted, sliced in nine, glyphs as large as the text, wrapped" )
{
    UiFixture f;
    const AssetId font = f.Font();
    const AssetId image = f.Image( 16 );
    Scene scene;
    const Entity canvas = UiFixture::Canvas( scene );
    const Entity panel = UiFixture::Box( scene, canvas, "panel", UiFixture::Sized( "200", "100" ) );
    scene.Add<UiImage>( panel, UiImage{ .mImage = AssetId{}, .mColor = Color{ 1.0f, 0.0f, 0.0f, 1.0f }, .mSlice = 0 } );
    const Entity frame = UiFixture::Box( scene, canvas, "frame", UiFixture::Sized( "100", "100" ) );
    scene.Add<UiImage>( frame, UiImage{ .mImage = image, .mColor = Color{}, .mSlice = 4 } );
    // As large as its text: "AA A" is 0.5 + 0.5 + 0.25 + 0.5 ems of 20 pixels.
    const Entity label = UiFixture::Box( scene, canvas, "label", UiFixture::Sized( "auto", "auto" ) );
    UiRect labelRect = UiFixture::Sized( "auto", "auto" );
    labelRect.mAlignSelf = Name::Declare( "start" );
    scene.Get<UiRect>( label ) = labelRect;
    scene.Add<UiText>( label, UiText{ .mText = "AA A",
                                      .mFont = font,
                                      .mSize = 20,
                                      .mColor = Color{},
                                      .mAlign = Name::Declare( "start" ),
                                      .mWrap = true } );
    // Narrower than its text: wrapped at the space.
    const Entity wrapped = UiFixture::Box( scene, canvas, "wrapped", UiFixture::Sized( "30", "auto" ) );
    scene.Add<UiText>( wrapped, UiText{ .mText = "AA A",
                                        .mFont = font,
                                        .mSize = 20,
                                        .mColor = Color{},
                                        .mAlign = Name::Declare( "end" ),
                                        .mWrap = true } );
    World world( f.mApp, std::move( scene ) );
    f.Frames( world );

    const UiScene& drawn = world.Get<UiScene>();
    REQUIRE( drawn.mCanvases.size() == 1 );
    CHECK_FALSE( drawn.mCanvases[0].mWorld );
    // The panel's color in linear light.
    const auto count = [&]( UiQuadKind kind ) {
        return ranges::count_if( drawn.mQuads, [&]( const UiQuad& quad ) { return quad.mKind == kind; } );
    };
    REQUIRE( not drawn.mQuads.empty() );
    CHECK( drawn.mQuads[0].mColor == vec4( 1.0f, 0.0f, 0.0f, 1.0f ) );
    CHECK( drawn.mQuads[0].mMax == vec2( 200.0f, 100.0f ) );
    // Nine for the frame, its corners 4 pixels and a quarter of the image.
    CHECK( drawn.mQuads[1].mMax == drawn.mQuads[1].mMin + vec2( 4.0f ) );
    CHECK( drawn.mQuads[1].mUvMax == vec2( 0.25f ) );
    CHECK( count( UiQuadKind::Image ) == 10 );

    const UiBox labelBox = UiFixture::BoxOf( world, label );
    CHECK( labelBox.mMax - labelBox.mMin == vec2( 35.0f, 20.0f ) );
    const UiBox wrappedBox = UiFixture::BoxOf( world, wrapped );
    CHECK( wrappedBox.mMax.y - wrappedBox.mMin.y == 40.0f );
    // Six glyphs of A; the second text's last line, one A, against its end.
    CHECK( count( UiQuadKind::Glyph ) == 6 );
    const UiQuad& last = drawn.mQuads.back();
    CHECK( last.mMax.x == doctest::Approx( wrappedBox.mMax.x ) );
    CHECK( last.mMin.y == doctest::Approx( wrappedBox.mMin.y + 20.0f + ( 0.8f - 0.7f ) * 20.0f ) );
}

TEST_CASE( "A click on a button calls its script's on_click; a press on a panel is the UI's, past it the game's" )
{
    UiFixture f;
    const AssetId script = f.Script( "scripts/start.luau", R"(
function on_click( self )
    record( "clicked " .. self.entity.name )
end
)" );
    Scene scene;
    const Entity canvas = UiFixture::Canvas( scene );
    const Entity panel = UiFixture::Box( scene, canvas, "panel", UiFixture::Sized( "400", "300" ) );
    scene.Add<UiImage>( panel );
    const Entity start = UiFixture::Box( scene, panel, "start", UiFixture::Sized( "200", "50" ) );
    scene.Add<UiImage>( start );
    scene.Add<UiButton>( start );
    scene.Add<Script>( start, Script{ .mAsset = script } );
    const Entity off = UiFixture::Box( scene, panel, "off", UiFixture::Sized( "200", "50" ) );
    scene.Add<UiButton>( off, UiButton{ .mDisabled = true } );
    World world( f.mApp, std::move( scene ) );
    f.Frames( world );
    UiWorld& ui = world.Get<UiWorld>();

    // Hovered, then pressed: its image tinted so.
    ui.Take( MouseMove{ .mPosition = vec2( 100.0f, 25.0f ), .mDelta = vec2( 0.0f ) } );
    CHECK( ui.Hovered() == start );
    f.Frames( world, 1 );
    const auto tintOf = [&]( Entity ) {
        for ( const UiQuad& quad : world.Get<UiScene>().mQuads )
            if ( quad.mMin == vec2( 0.0f ) and quad.mMax == vec2( 200.0f, 50.0f ) )
                return quad.mColor;
        return vec4( -1.0f );
    };
    CHECK( tintOf( start ).r < 1.0f );

    CHECK( UiFixture::Click( world, vec2( 100.0f, 25.0f ) ) );
    f.Frames( world, 1 );
    CHECK( f.mRecorded == vector<string>{ "clicked start" } );
    // Pressed on the button, let go off it: no click.
    ui.Take( MouseDown{ .mButton = MouseButton::Left, .mPosition = vec2( 100.0f, 25.0f ) } );
    ui.Take( MouseUp{ .mButton = MouseButton::Left, .mPosition = vec2( 300.0f, 250.0f ) } );
    // A disabled one is no button at all; the panel under it takes the press,
    // and its release.
    CHECK( UiFixture::Click( world, vec2( 100.0f, 75.0f ) ) );
    f.Frames( world, 1 );
    CHECK( f.mRecorded.size() == 1 );
    // Past the UI: the game's.
    CHECK_FALSE( ui.Take( MouseDown{ .mButton = MouseButton::Left, .mPosition = vec2( 900.0f, 600.0f ) } ) );
    CHECK_FALSE( ui.Take( MouseUp{ .mButton = MouseButton::Left, .mPosition = vec2( 900.0f, 600.0f ) } ) );
    // A finger, its positions shares of the screen.
    CHECK( ui.Take( TouchDown{ .mFinger = 1, .mPosition = vec2( 100.0f / 1280.0f, 25.0f / 720.0f ) } ) );
    CHECK( ui.Take( TouchUp{ .mFinger = 1, .mPosition = vec2( 100.0f / 1280.0f, 25.0f / 720.0f ) } ) );
    f.Frames( world, 1 );
    CHECK( f.mRecorded == vector<string>{ "clicked start", "clicked start" } );
}

TEST_CASE( "A press on a button's label presses the button; one on a row that draws nothing goes through it" )
{
    UiFixture f;
    const AssetId script = f.Script( "scripts/item.luau", R"(
function on_click( self )
    record( self.entity.name )
end
)" );
    Scene scene;
    const Entity canvas = UiFixture::Canvas( scene );
    const auto button = [&]( string_view name, bool disabled ) {
        const Entity made = UiFixture::Box( scene, canvas, name, UiFixture::Sized( "200", "50" ) );
        scene.Add<UiImage>( made );
        scene.Add<UiButton>( made, UiButton{ .mDisabled = disabled } );
        scene.Add<Script>( made, Script{ .mAsset = script } );
        // Over the whole of it, an icon in a row of its own.
        const Entity row = UiFixture::Box( scene, made, "row", UiFixture::Sized( "200", "50" ) );
        const Entity icon = UiFixture::Box( scene, row, "icon", UiFixture::Sized( "100", "50" ) );
        scene.Add<UiImage>( icon );
        return made;
    };
    const Entity play = button( "play", false );
    button( "locked", true );
    // Another canvas over them, its column as large as the screen.
    const Entity over = UiFixture::Canvas( scene, UiCanvas{ .mOrder = 5 } );
    UiFixture::Box( scene, over, "column", UiFixture::Sized( "1280", "720" ) );
    World world( f.mApp, std::move( scene ) );
    f.Frames( world );
    UiWorld& ui = world.Get<UiWorld>();

    for ( const f32 x : { 50.0f, 150.0f } )
    {
        CAPTURE( x );
        ui.Take( MouseMove{ .mPosition = vec2( x, 25.0f ), .mDelta = vec2( 0.0f ) } );
        CHECK( ui.Hovered() == play );
        CHECK( UiFixture::Click( world, vec2( x, 25.0f ) ) );
        f.Frames( world, 1 );
        CHECK( std::exchange( f.mRecorded, {} ) == vector<string>{ "play" } );
    }
    // A disabled button's picture: the UI's, and nothing pressed.
    CHECK( UiFixture::Click( world, vec2( 50.0f, 75.0f ) ) );
    CHECK( ui.Hovered() == Entity::Null );
    f.Frames( world, 1 );
    CHECK( f.mRecorded.empty() );
    // The empty column is the game's.
    CHECK_FALSE( UiFixture::Click( world, vec2( 900.0f, 600.0f ) ) );
}

TEST_CASE( "The arrows and a gamepad's pad move the focus between buttons, Enter and south press them, Tab goes round" )
{
    UiFixture f;
    const AssetId script = f.Script( "scripts/item.luau", R"(
function on_click( self )
    record( self.entity.name )
end
)" );
    Scene scene;
    const Entity canvas = UiFixture::Canvas( scene );
    vector<Entity> items;
    for ( const string_view name : { "play", "options", "quit" } )
    {
        const Entity item = UiFixture::Box( scene, canvas, name, UiFixture::Sized( "200", "40" ) );
        scene.Add<UiButton>( item );
        scene.Add<Script>( item, Script{ .mAsset = script } );
        items.push_back( item );
    }
    const Entity hud = UiFixture::Canvas( scene, UiCanvas{ .mNavigation = false } );
    const Entity ammo = UiFixture::Box( scene, hud, "ammo", UiFixture::Sized( "50", "50" ) );
    scene.Add<UiButton>( ammo );
    World world( f.mApp, std::move( scene ) );
    f.Frames( world );
    UiWorld& ui = world.Get<UiWorld>();

    CHECK( ui.Focused() == Entity::Null );
    CHECK( ui.Take( KeyDown{ .mKey = Key::Down } ) );
    CHECK( ui.Take( KeyUp{ .mKey = Key::Down } ) );
    CHECK( ui.Focused() == items[0] );
    ui.Take( KeyDown{ .mKey = Key::Down } );
    ui.Take( GamepadButtonDown{ .mGamepad = 0, .mButton = GamepadButton::DpadDown } );
    CHECK( ui.Focused() == items[2] );
    // Nothing further down: it stays.
    ui.Take( KeyDown{ .mKey = Key::Down } );
    CHECK( ui.Focused() == items[2] );
    ui.Take( KeyDown{ .mKey = Key::Up } );
    CHECK( ui.Take( KeyDown{ .mKey = Key::Enter } ) );
    CHECK( ui.Take( GamepadButtonDown{ .mGamepad = 0, .mButton = GamepadButton::South } ) );
    ui.Take( KeyDown{ .mKey = Key::Tab } );
    ui.Take( KeyDown{ .mKey = Key::Tab } );
    CHECK( ui.Focused() == items[0] );
    f.Frames( world, 1 );
    CHECK( f.mRecorded == vector<string>{ "options", "options" } );
    // Keys the UI does not use are the game's.
    CHECK_FALSE( ui.Take( KeyDown{ .mKey = Key::W } ) );
    // The HUD's button is no stop on the way.
    ui.Focus( items[2] );
    ui.Take( KeyDown{ .mKey = Key::Right } );
    CHECK( ui.Focused() == items[2] );
}

TEST_CASE( "A toggle turns over and a slider slides, by the pointer and the arrows, each telling on_change" )
{
    UiFixture f;
    const AssetId script = f.Script( "scripts/setting.luau", R"(
function on_change( self, value: number | boolean )
    record( self.entity.name .. " " .. tostring( value ) )
end
)" );
    Scene scene;
    const Entity canvas = UiFixture::Canvas( scene );
    const Entity sound = UiFixture::Box( scene, canvas, "sound", UiFixture::Sized( "40", "40" ) );
    scene.Add<UiToggle>( sound );
    scene.Add<Script>( sound, Script{ .mAsset = script } );
    const Entity volume = UiFixture::Box( scene, canvas, "volume", UiFixture::Sized( "200", "20" ) );
    scene.Add<UiSlider>( volume, UiSlider{ .mValue = 0.5f, .mMin = 0, .mMax = 10, .mStep = 1 } );
    scene.Add<UiImage>( volume );
    scene.Add<Script>( volume, Script{ .mAsset = script } );
    World world( f.mApp, std::move( scene ) );
    f.Frames( world );
    UiWorld& ui = world.Get<UiWorld>();

    CHECK( UiFixture::Click( world, vec2( 20.0f, 20.0f ) ) );
    CHECK( world.GetScene().Get<UiToggle>( sound ).mOn );
    // Dragged a quarter across, by whole steps.
    ui.Take( MouseMove{ .mPosition = vec2( 10.0f, 50.0f ), .mDelta = vec2( 0.0f ) } );
    ui.Take( MouseDown{ .mButton = MouseButton::Left, .mPosition = vec2( 10.0f, 50.0f ) } );
    ui.Take( MouseMove{ .mPosition = vec2( 52.0f, 50.0f ), .mDelta = vec2( 42.0f, 0.0f ) } );
    ui.Take( MouseUp{ .mButton = MouseButton::Left, .mPosition = vec2( 52.0f, 50.0f ) } );
    CHECK( world.GetScene().Get<UiSlider>( volume ).mValue == 3.0f );
    // A step by the arrows, the focus on it.
    ui.Focus( volume );
    CHECK( ui.Take( KeyDown{ .mKey = Key::Right } ) );
    CHECK( world.GetScene().Get<UiSlider>( volume ).mValue == 4.0f );
    f.Frames( world, 2 );
    CHECK( f.mRecorded == vector<string>{ "sound true", "volume 1", "volume 3", "volume 4" } );
    // Its fill as far as its value.
    for ( const UiQuad& quad : world.Get<UiScene>().mQuads )
        if ( quad.mMin == vec2( 0.0f, 40.0f ) and quad.mMax.y == 60.0f and quad.mMax.x < 200.0f )
            CHECK( quad.mMax.x == doctest::Approx( 80.0f ) );
}

TEST_CASE( "A ui_input takes what is typed once pressed: letters where the caret is, what is pasted, Enter at the end" )
{
    UiFixture f;
    const AssetId script = f.Script( "scripts/name.luau", R"(
function on_change( self, value: number | boolean | string ) record( "now " .. tostring( value ) ) end
function on_submit( self, text: string ) record( "done " .. text ) end
)" );
    Scene scene;
    const Entity canvas = UiFixture::Canvas( scene );
    const Entity name = UiFixture::Box( scene, canvas, "name", UiFixture::Sized( "200", "40" ) );
    scene.Add<UiText>( name, UiText{ .mText = "", .mFont = f.Font(), .mSize = 20, .mColor = {}, .mWrap = false } );
    scene.Add<UiInput>( name, UiInput{ .mPlaceholder = "AAAA", .mMostLetters = 5, .mCaret = {} } );
    scene.Add<Script>( name, Script{ .mAsset = script } );
    World world( f.mApp, std::move( scene ) );
    f.Frames( world );
    UiWorld& ui = world.Get<UiWorld>();
    const auto text = [&] { return world.GetScene().Get<UiText>( name ).mText; };
    const auto letters = [&] { return world.Get<UiScene>().mQuads.size(); };
    const auto press = [&]( Key key ) {
        CHECK( ui.Take( KeyDown{ .mKey = key } ) );
        CHECK( ui.Take( KeyUp{ .mKey = key } ) );
    };
    CHECK( letters() == 4 );
    CHECK_FALSE( ui.TakesText() );
    CHECK_FALSE( ui.Take( KeyDown{ .mKey = Key::W } ) );

    UiFixture::Click( world, vec2( 20.0f, 20.0f ) );
    CHECK( ui.TakesText() );
    f.Frames( world, 1 );
    // Nothing but the caret.
    CHECK( letters() == 1 );
    press( Key::W );
    CHECK( ui.Take( TextInput{ .mText = "Я" } ) );
    CHECK( ui.Take( TextInput{ .mText = "A" } ) );
    press( Key::Left );
    press( Key::Left );
    CHECK( ui.Take( TextInput{ .mText = "A" } ) );
    CHECK( text() == "AЯA" );
    press( Key::Delete );
    CHECK( text() == "AA" );
    press( Key::End );
    press( Key::Backspace );
    CHECK( text() == "A" );
    // As much of it as there is room for, on one line.
    ui.SetClipboard( [] { return "1\n23456"s; } );
    CHECK( ui.Take( KeyDown{ .mKey = Key::LeftCtrl } ) );
    press( Key::V );
    press( Key::LeftCtrl );
    CHECK( text() == "A1234" );
    f.mRecorded.clear();
    press( Key::Enter );
    CHECK_FALSE( ui.TakesText() );
    CHECK_FALSE( ui.Take( KeyDown{ .mKey = Key::W } ) );
    f.Frames( world, 2 );
    CHECK( f.mRecorded.back() == "done A1234" );
    // A press elsewhere is the end of it too.
    UiFixture::Click( world, vec2( 20.0f, 20.0f ) );
    CHECK( ui.TakesText() );
    UiFixture::Click( world, vec2( 600.0f, 600.0f ) );
    CHECK_FALSE( ui.TakesText() );
}

TEST_CASE( "A world canvas puts its pixels about its entity, Y down; a wrong length is said once" )
{
    LogWatch log;
    UiFixture f;
    Scene scene;
    const Entity canvas =
        UiFixture::Canvas( scene, UiCanvas{ .mWidth = 200, .mHeight = 50, .mWorld = true, .mPixelsPerUnit = 100 } );
    scene.Add<Transform>( canvas, Transform{ .mPosition = { 0.0f, 2.0f, 0.0f } } );
    UiRect wrong = UiFixture::Sized( "12px", "10" );
    wrong.mDirection = Name::Declare( "diagonal" );
    const Entity bar = UiFixture::Box( scene, canvas, "bar", wrong );
    World world( f.mApp, std::move( scene ) );
    f.Frames( world, 5 );

    const UiCanvasView& view = world.Get<UiScene>().mCanvases.at( 0 );
    CHECK( view.mWorld );
    // Its top left corner a unit left and a quarter up of the entity.
    CHECK( glm::length( vec3( view.mToWorld * vec4( 0.0f, 0.0f, 0.0f, 1.0f ) ) - vec3( -1.0f, 2.25f, 0.0f ) ) < 1e-5f );
    CHECK( glm::length( vec3( view.mToWorld * vec4( 200.0f, 50.0f, 0.0f, 1.0f ) ) - vec3( 1.0f, 1.75f, 0.0f ) ) <
           1e-5f );
    size_t said = 0;
    for ( const LogEntry& entry : log.Entries() )
        said += entry.mText.find( "/menu/bar: ui_rect.width: \"12px\" is not \"auto\", pixels (\"120\") or a share "
                                  "(\"50%\"); ui_rect.direction: diagonal is not one of column, row" ) != string::npos;
    CHECK( said == 1 );
    // Laid out still, as well as it can be.
    CHECK( UiFixture::BoxOf( world, bar ).mMax.y == 10.0f );
}

TEST_CASE( "What the UI gives scripts is declared, and ui.focus moves the focus" )
{
    UiFixture f;
    const string declarations = WriteScriptDeclarations( f.mApp );
    CHECK( declarations.find( "declare ui: {\n    focus: (target: entity?) -> (),\n" ) != string::npos );
    CHECK( declarations.find( "--     on_click( self )\n" ) != string::npos );
    CHECK( declarations.find( "--     on_change( self, value: number | boolean | string )\n" ) != string::npos );
    CHECK( declarations.find( "declare extern type ui_text with\n" ) != string::npos );

    const AssetId script = f.Script( "scripts/menu.luau", R"(
function on_start( self )
    ui.focus( self.entity )
end
function on_update( self, dt: number )
    record( tostring( ui.focused() == self.entity ) )
end
)" );
    Scene scene;
    const Entity canvas = UiFixture::Canvas( scene );
    const Entity play = UiFixture::Box( scene, canvas, "play", UiFixture::Sized( "100", "40" ) );
    scene.Add<UiButton>( play );
    scene.Add<Script>( play, Script{ .mAsset = script } );
    World world( f.mApp, std::move( scene ) );
    f.Frames( world, 4 );
    REQUIRE( not f.mRecorded.empty() );
    CHECK( f.mRecorded.back() == "true" );
    CHECK( world.Get<UiWorld>().Focused() == play );
}

TEST_CASE( "A text with a key says the language's, as large as that is, and its own when no language has it" )
{
    UiFixture ui;
    RegisterLanguageLoader( ui.mAssets );
    const auto settings = CreateRef<PlayerSettings>();
    // After the UI here, which finds it all the same.
    ui.mApp.AddModule( LocalizationModule( CreateRef<Localization>( ui.mAssets ), settings ) );
    ui.Add( "en.lang", R"({ "version": 1, "texts": { "short": "A", "long": "AA" } })", cLanguageKind );
    ui.Add( "ru.lang", R"({ "version": 1, "texts": { "short": "AAAA", "long": "AA" } })", cLanguageKind );
    Scene scene;
    const Entity canvas = UiFixture::Canvas( scene );
    const auto text = [&]( string_view name, string_view key ) {
        UiRect rect;
        rect.mAlignSelf = "start"_n;
        const Entity entity = UiFixture::Box( scene, canvas, name, rect );
        UiText shown;
        shown.mText = "AAAAAA";
        shown.mKey = key;
        shown.mFont = ui.Font();
        shown.mSize = 20;
        scene.Add<UiText>( entity, std::move( shown ) );
        return entity;
    };
    const Entity keyed = text( "keyed", "short" );
    const Entity unknown = text( "unknown", "nowhere" );
    World world( ui.mApp, std::move( scene ) );
    const LogWatch log;
    const auto width = [&]( Entity entity ) {
        const UiBox box = *world.Get<UiWorld>().TryBox( entity );
        return box.mMax.x - box.mMin.x;
    };
    ui.Frames( world );
    CHECK( width( keyed ) == doctest::Approx( 10.0f ) );
    CHECK( width( unknown ) == doctest::Approx( 60.0f ) );
    CHECK( log.Entries().size() == 1 );
    REQUIRE( settings->TrySet( "language", "ru"s ) );
    ui.Frames( world );
    CHECK( width( keyed ) == doctest::Approx( 40.0f ) );
}

TEST_CASE( "What is laid out follows every change after it: a rect, a text, its size, its font, whose child it is" )
{
    UiFixture f;
    Scene scene;
    const Entity canvas = UiFixture::Canvas( scene );
    UiRect row = UiFixture::Sized( "600", "100" );
    row.mDirection = "row"_n;
    row.mAlign = "start"_n;
    const Entity first = UiFixture::Box( scene, canvas, "first", row );
    const Entity second = UiFixture::Box( scene, canvas, "second", row );
    const Entity box = UiFixture::Box( scene, first, "box", UiFixture::Sized( "50", "20" ) );
    const Entity label = UiFixture::Box( scene, first, "label", UiRect{} );
    scene.Add<UiText>( label, UiText{ .mText = "AA", .mFont = f.Font(), .mSize = 20, .mColor = {} } );
    World world( f.mApp, std::move( scene ) );
    Scene& live = world.GetScene();
    const auto at = [&]( Entity entity ) {
        const UiBox found = UiFixture::BoxOf( world, entity );
        return vec4( found.mMin, found.mMax - found.mMin );
    };
    const auto glyphs = [&] { return world.Get<UiScene>().mQuads.size(); };
    f.Frames( world );
    CHECK( at( label ) == vec4( 50, 0, 20, 20 ) );
    CHECK( glyphs() == 2 );

    live.Get<UiRect>( box ).mWidth = "80";
    f.Frames( world, 1 );
    CHECK( at( label ) == vec4( 80, 0, 20, 20 ) );
    live.Get<UiText>( label ).mText = "AAAA";
    f.Frames( world, 1 );
    CHECK( at( label ) == vec4( 80, 0, 40, 20 ) );
    CHECK( glyphs() == 4 );
    live.Get<UiText>( label ).mSize = 40;
    f.Frames( world, 1 );
    CHECK( at( label ) == vec4( 80, 0, 80, 40 ) );

    FontAsset wide = HandFont();
    wide.mGlyphs[1].mAdvance = 1.0f;
    f.Add( "fonts/hand.ttf", WriteFontAsset( wide ), cFontKind );
    REQUIRE( f.mAssets.TryReload( *AssetPath::TryFrom( "fonts/hand.ttf" ) ) );
    f.Frames( world, 1 );
    CHECK( at( label ) == vec4( 80, 0, 160, 40 ) );

    // Before what it stood after, and then in another row; the last to
    // leave makes a text of what it stood in.
    REQUIRE( TrySetParent( live, label, first, 0 ) );
    f.Frames( world, 1 );
    CHECK( at( label ) == vec4( 0, 0, 160, 40 ) );
    CHECK( at( box ) == vec4( 160, 0, 80, 20 ) );
    REQUIRE( TrySetParent( live, box, second ) );
    REQUIRE( TrySetParent( live, label, second ) );
    live.Add<UiText>( first, UiText{ .mText = "A", .mFont = f.Font(), .mSize = 20, .mColor = {} } );
    f.Frames( world, 1 );
    CHECK( at( box ) == vec4( 0, 100, 80, 20 ) );
    CHECK( at( label ) == vec4( 80, 100, 160, 40 ) );
    REQUIRE( TrySetParent( live, label, first ) );
    live.Remove<UiText>( first );
    f.Frames( world, 1 );
    CHECK( at( label ) == vec4( 0, 0, 160, 40 ) );

    // One gone leaves its place.
    live.Destroy( box );
    REQUIRE( TrySetParent( live, label, second ) );
    f.Frames( world, 1 );
    CHECK( at( label ) == vec4( 0, 100, 160, 40 ) );
}
