// Scatters: where their models stand, worked out with no GPU, and kept in
// step with their ground; what is drawn of them; materials cut out by their
// alpha and moved by the wind. The drawing is not on the web, as
// gpu_test.cpp.
#include "bubble/assets/model_primitives.hpp"
#include "bubble/render/scatter.hpp"
#include "bubble/types/algorithm.hpp"
#ifndef __EMSCRIPTEN__
#include "render/render_fixture.hpp"
#endif
#include <doctest.h>

using namespace bubble;

namespace
{
vector<vec3> FeetOf( const ScatterLayout& layout )
{
    vector<vec3> feet;
    for ( const ScatterPlace& place : layout.mPlaces )
        feet.push_back( vec3( place.mWorld[3] ) );
    return feet;
}

ScatterLayout On( const Scatter& scatter, const ModelAsset& ground, const mat4& world = mat4( 1.0f ) )
{
    static const ModelAsset sTree = MakeBox( vec3( 1.0f, 4.0f, 1.0f ) );
    static const ModelAsset sStone = MakeSphere( 0.5f );
    return PlacesOf( scatter, ground, world, { sTree, sStone } );
}
}

TEST_CASE( "A scatter's places are as many as its density says, on the ground, the same every time" )
{
    const ModelAsset ground = MakePlane( 100.0f );
    const mat4 raised = glm::translate( mat4( 1.0f ), vec3( 10.0f, 3.0f, 0.0f ) );
    const ScatterLayout layout =
        On( Scatter{ .mDensity = 2.0f, .mMinScale = 0.5f, .mMaxScale = 2.0f }, ground, raised );
    CHECK( layout.mPlaces.size() > 180 );
    CHECK( layout.mPlaces.size() < 220 );
    size_t trees = 0;
    for ( const ScatterPlace& place : layout.mPlaces )
    {
        const vec3 foot( place.mWorld[3] );
        CHECK( foot.y == doctest::Approx( 3.0f ) );
        CHECK( abs( foot.x - 10.0f ) <= 50.0f );
        CHECK( abs( foot.z ) <= 50.0f );
        CHECK( place.mScale >= 0.5f );
        CHECK( place.mScale <= 2.0f );
        // Upright, of its size, not turned inside out.
        CHECK( glm::length( vec3( place.mWorld[1] ) - vec3( 0.0f, place.mScale, 0.0f ) ) < 1e-4f );
        CHECK( glm::determinant( mat3( place.mWorld ) ) > 0.0f );
        trees += place.mModel == 0 ? 1 : 0;
    }
    // Both models, about as often.
    CHECK( trees > layout.mPlaces.size() / 3 );
    CHECK( trees < layout.mPlaces.size() * 2 / 3 );
    // Nothing in the way of who walks unless it says so.
    CHECK( layout.mTrunks.empty() );

    // Every place in one cell, whose box has its foot.
    u32 next = 0;
    for ( const ScatterCell& cell : layout.mCells )
    {
        CHECK( cell.mFirst == next );
        next += cell.mCount;
        for ( u32 at = cell.mFirst; at < next; ++at )
        {
            const vec3 foot( layout.mPlaces[at].mWorld[3] );
            CHECK( glm::all( glm::lessThanEqual( cell.mMin, foot ) ) );
            CHECK( glm::all( glm::greaterThanEqual( cell.mMax, foot ) ) );
        }
    }
    CHECK( next == layout.mPlaces.size() );

    const Scatter same{ .mDensity = 2.0f, .mMinScale = 0.5f, .mMaxScale = 2.0f };
    CHECK( FeetOf( On( same, ground, raised ) ) == FeetOf( layout ) );
    Scatter other = same;
    other.mSeed = 2;
    CHECK( FeetOf( On( other, ground, raised ) ) != FeetOf( layout ) );
}

TEST_CASE( "A scatter keeps off steep ground, leans with it, sinks in it and leaves gaps between its groves" )
{
    const ModelAsset ground = MakePlane( 60.0f );
    const mat4 tilted = glm::rotate( mat4( 1.0f ), glm::radians( 30.0f ), vec3( 1.0f, 0.0f, 0.0f ) );
    Scatter scatter{ .mDensity = 10.0f, .mMinScale = 1.0f, .mMaxScale = 1.0f, .mMaxSlope = glm::radians( 25.0f ) };
    CHECK( On( scatter, ground, tilted ).mPlaces.empty() );
    scatter.mMaxSlope = glm::radians( 35.0f );
    const ScatterLayout upright = On( scatter, ground, tilted );
    REQUIRE_FALSE( upright.mPlaces.empty() );
    CHECK( vec3( upright.mPlaces[0].mWorld[1] ) == vec3( 0.0f, 1.0f, 0.0f ) );

    scatter.mLean = 1.0f;
    scatter.mSink = 0.5f;
    const vec3 normal( 0.0f, cos( glm::radians( 30.0f ) ), sin( glm::radians( 30.0f ) ) );
    const ScatterLayout leaning = On( scatter, ground, tilted );
    REQUIRE( leaning.mPlaces.size() == upright.mPlaces.size() );
    CHECK( glm::length( vec3( leaning.mPlaces[0].mWorld[1] ) - normal ) < 1e-3f );
    CHECK( glm::length( vec3( leaning.mPlaces[0].mWorld[3] ) + normal * 0.5f - vec3( upright.mPlaces[0].mWorld[3] ) ) <
           1e-3f );

    // In groves it stands where it did, only not everywhere.
    const Scatter even{ .mDensity = 20.0f };
    Scatter groves = even;
    groves.mPatches = 1.0f;
    groves.mPatchSize = 12.0f;
    const vector<vec3> all = FeetOf( On( even, ground ) );
    const vector<vec3> some = FeetOf( On( groves, ground ) );
    CHECK( some.size() > all.size() / 8 );
    CHECK( some.size() < all.size() * 3 / 4 );
    CHECK( ranges::all_of( some, [&]( const vec3& foot ) { return ranges::contains( all, foot ); } ) );
}

TEST_CASE( "A scatter's trunks are as thick as it says and as high as its models, by their scale" )
{
    const ScatterLayout layout =
        PlacesOf( Scatter{ .mDensity = 1.0f, .mMinScale = 2.0f, .mMaxScale = 2.0f, .mTrunk = 0.3f }, MakePlane( 40.0f ),
                  mat4( 1.0f ), { MakeBox( vec3( 1.0f, 4.0f, 1.0f ) ) } );
    REQUIRE( layout.mTrunks.size() == layout.mPlaces.size() );
    REQUIRE_FALSE( layout.mTrunks.empty() );
    CHECK( layout.mTrunks[0].first.w == doctest::Approx( 0.6f ) );
    // The box's half over its middle, twice as large.
    CHECK( layout.mTrunks[0].second == doctest::Approx( 4.0f ) );
}

TEST_CASE( "No ground, no models or no density, and there is nothing" )
{
    CHECK( On( Scatter{}, ModelAsset() ).mPlaces.empty() );
    CHECK( On( Scatter{ .mDensity = 0.0f }, MakePlane( 40.0f ) ).mPlaces.empty() );
    CHECK( PlacesOf( Scatter{}, MakePlane( 40.0f ), mat4( 1.0f ), {} ).mPlaces.empty() );
    // Far too many asked for are as many as there may be.
    const size_t most = On( Scatter{ .mDensity = 10000.0f }, MakePlane( 1000.0f ) ).mPlaces.size();
    CHECK( most > cMostPlaces * 9 / 10 );
    CHECK( most <= cMostPlaces * 11 / 10 );
}

#ifndef __EMSCRIPTEN__
namespace
{
using namespace bubble::test;

constexpr i32 cSize = 96;
constexpr vec3 cDown( -1.5707963f, 0.0f, 0.0f );

// White ground 20 across under a white sky, the eye over its middle looking
// straight down: X is right, -Z up the picture.
struct Glade : RenderFixture
{
    Scene mScene;
    Entity mEye;
    Entity mGround;

    Glade() : RenderFixture( cSize )
    {
        mApp.AddModule( ScatterModule( mAssets ) );
        const Color white{ .mR = 1.0f, .mG = 1.0f, .mB = 1.0f, .mA = 1.0f };
        mScene.Add<Sky>( Child( "sky" ), Sky{ .mZenith = white, .mHorizon = white, .mGround = white } );
        mEye = Child( "eye" );
        mScene.Add<Transform>( mEye, Transform{ .mPosition = { 0.0f, 16.0f, 0.0f }, .mRotation = cDown } );
        mScene.Add<Camera>( mEye );
        mGround = Child( "ground" );
        mScene.Add<Transform>( mGround );
        mScene.Add<Model>( mGround, Model{ .mAsset = ImportModel( "models/ground.glb", MakePlane( 20.0f ) ),
                                           .mMaterials = { Rough( "white", "[ 0.8, 0.8, 0.8, 1 ]" ) },
                                           .mTint = {} } );
    }

    Entity Child( string_view name, Entity parent = Entity::Null )
    {
        return CreateChild( mScene, parent == Entity::Null ? mScene.Root() : parent, Make( name ) );
    }

    AssetId Rough( string_view name, string_view color, string_view more = "" )
    {
        return ImportMaterial( format( "materials/{}.mat", name ),
                               format( R"({{ {} "params": {{ "base_color": {}, "roughness": 1 }} }})", more, color ) );
    }

    // A model wearing a material of its own, as an import leaves one.
    AssetId Worn( string_view name, ModelAsset model, const AssetId& material )
    {
        for ( ModelMesh& mesh : model.mMeshes )
            mesh.mMaterialId = material;
        return ImportModel( format( "models/{}.glb", name ), model );
    }

    // Boards leaves are cut out of: only the right half of the image is.
    AssetId HalfImage()
    {
        TextureAsset image;
        image.mSrgb = true;
        TextureMip mip{ .mWidth = 8, .mHeight = 8, .mPixels = {} };
        for ( u32 at = 0; at < 64; ++at )
            for ( const u8 byte : { u8{ 255 }, u8{ 40 }, u8{ 40 }, at % 8 < 4 ? u8{ 0 } : u8{ 255 } } )
                mip.mPixels.push_back( byte );
        image.mMips.push_back( std::move( mip ) );
        return Import( "images/half.png", WriteTextureAsset( image ), cTextureKind );
    }
};

// The share of a part of the picture that is redder than the ground.
f32 RedOf( const vector<u8>& pixels, vec2 from = vec2( 0.0f ), vec2 to = vec2( 1.0f ) )
{
    i32 red = 0;
    i32 all = 0;
    for ( i32 y = static_cast<i32>( from.y * cSize ); y < static_cast<i32>( to.y * cSize ); ++y )
        for ( i32 x = static_cast<i32>( from.x * cSize ); x < static_cast<i32>( to.x * cSize ); ++x )
        {
            const vec3 color = ColorAt( pixels, cSize, x, y );
            red += color.r > color.g * 1.5f ? 1 : 0;
            ++all;
        }
    return static_cast<f32>( red ) / static_cast<f32>( all );
}
}

TEST_CASE( "A scatter under a model is drawn over it in its models' own materials, and follows it and its fields" )
{
    Glade f;
    const AssetId red = f.Rough( "red", "[ 0.8, 0.02, 0.02, 1 ]" );
    const Entity stones = f.Child( "stones", f.mGround );
    f.mScene.Add<Transform>( stones );
    f.mScene.Add<Scatter>(
        stones, Scatter{ .mModels = { f.Worn( "stone", MakeBox( vec3( 1.0f ) ), red ) }, .mDensity = 20.0f } );
    World world( f.mApp, std::move( f.mScene ) );
    const f32 covered = RedOf( f.Draw( world ) );
    CHECK( covered > 0.08f );
    CHECK( covered < 0.5f );
    const auto layout = world.GetScene().Get<ScatterRuntime>( stones ).mLayout;
    CHECK( layout->mPlaces.size() > 60 );
    // All alike, they are a call or two each pass, not one each.
    CHECK( f.mView.Stats().mDrawCalls < 20 );

    // Nothing changed, nothing is worked out again.
    f.Draw( world );
    CHECK( world.GetScene().Get<ScatterRuntime>( stones ).mLayout == layout );

    // The ground goes, and they with it.
    const ComponentTypes& types = f.mApp.GetComponentTypes();
    const auto set = [&]( Entity entity, Name type, string_view field, MetaAny value ) {
        REQUIRE( types.TrySetField( world.GetScene(), entity, *types.TryFind( type ), *FieldPath::TryParse( field ),
                                    std::move( value ) ) );
    };
    set( f.mGround, "transform"_n, "position", MetaAny( vec3( 14.0f, 0.0f, 0.0f ) ) );
    const vector<u8> moved = f.Draw( world );
    CHECK( RedOf( moved, vec2( 0.0f ), vec2( 0.3f, 1.0f ) ) == 0.0f );
    CHECK( RedOf( moved, vec2( 0.75f, 0.0f ), vec2( 1.0f ) ) > 0.08f );
    set( f.mGround, "transform"_n, "position", MetaAny( vec3( 0.0f ) ) );

    set( stones, "scatter"_n, "density", MetaAny( 2.0f ) );
    const f32 thin = RedOf( f.Draw( world ) );
    CHECK( thin > 0.0f );
    CHECK( thin < covered * 0.5f );
    // Nearer than the eye is, there are none.
    set( stones, "scatter"_n, "distance", MetaAny( 10.0f ) );
    CHECK( RedOf( f.Draw( world ) ) == 0.0f );
    set( stones, "scatter"_n, "distance", MetaAny( 200.0f ) );
    CHECK( RedOf( f.Draw( world ) ) > 0.0f );
    world.GetScene().Remove<Scatter>( stones );
    CHECK( RedOf( f.Draw( world ) ) == 0.0f );
    CHECK_FALSE( world.GetScene().Has<ScatterRuntime>( stones ) );
}

namespace
{
// How far one picture is from another, on average, 0 to 1.
f32 Apart( const vector<u8>& one, const vector<u8>& other )
{
    f64 sum = 0;
    for ( size_t at = 0; at < one.size(); ++at )
        sum += abs( static_cast<f64>( one[at] ) - static_cast<f64>( other[at] ) );
    return static_cast<f32>( sum / 255.0 / static_cast<f64>( one.size() ) );
}
}

TEST_CASE( "Far off, a scatter's heavy models are pictures of themselves, from any side as they are" )
{
    Glade f;
    // A red ball on a white post, a green block to one side of it: another
    // from each side.
    ModelAsset tree = MakeSphere( 1.0f );
    for ( ModelVertex& vertex : tree.mMeshes[0].mVertices )
        vertex.mPosition.y += 3.0f;
    const auto add = [&]( vec3 size, vec3 place, const AssetId& material ) {
        ModelMesh mesh = MakeBox( size ).mMeshes[0];
        for ( ModelVertex& vertex : mesh.mVertices )
            vertex.mPosition += place;
        mesh.mMaterialId = material;
        tree.mMeshes.push_back( std::move( mesh ) );
    };
    const AssetId red = f.Rough( "red", "[ 0.8, 0.02, 0.02, 1 ]" );
    tree.mMeshes[0].mMaterialId = red;
    add( vec3( 0.4f, 2.4f, 0.4f ), vec3( 0.0f, 1.2f, 0.0f ), f.Rough( "white post", "[ 0.8, 0.8, 0.8, 1 ]" ) );
    add( vec3( 1.0f ), vec3( 1.3f, 2.5f, 0.0f ), f.Rough( "green", "[ 0.02, 0.6, 0.02, 1 ]" ) );
    tree.mMin = vec3( -1.0f, 0.0f, -1.0f );
    tree.mMax = vec3( 1.8f, 4.0f, 1.0f );
    REQUIRE( tree.mMeshes[0].mLods[0].mIndices.size() / 3 >= 600 );
    const Entity wood = f.Child( "wood", f.mGround );
    f.mScene.Add<Transform>( wood );
    f.mScene.Add<Scatter>( wood, Scatter{ .mModels = { f.ImportModel( "models/tree.glb", tree ) },
                                          .mDensity = 3.0f,
                                          .mMinScale = 1.0f,
                                          .mMaxScale = 1.0f } );
    const Entity sun = f.Child( "sun" );
    f.mScene.Add<Transform>( sun, Transform{ .mRotation = { -0.8f, 0.7f, 0.0f } } );
    f.mScene.Add<DirectionalLight>( sun );
    World world( f.mApp, std::move( f.mScene ) );
    const ComponentTypes& types = f.mApp.GetComponentTypes();
    const auto set = [&]( Entity entity, Name type, string_view field, MetaAny value ) {
        REQUIRE( types.TrySetField( world.GetScene(), entity, *types.TryFind( type ), *FieldPath::TryParse( field ),
                                    std::move( value ) ) );
    };
    const auto look = [&]( f32 around, f32 up ) {
        const vec3 toward( sin( around ) * cos( up ), sin( up ), cos( around ) * cos( up ) );
        set( f.mEye, "transform"_n, "position", MetaAny( vec3( 0.0f, 1.5f, 0.0f ) + toward * 60.0f ) );
        set( f.mEye, "transform"_n, "rotation", MetaAny( vec3( -up, around, 0.0f ) ) );
    };
    set( f.mEye, "camera"_n, "fov", MetaAny( glm::radians( 19.0f ) ) );

    for ( const vec2 from : { vec2( 0.0f, 0.1f ), vec2( 1.3f, 0.1f ), vec2( 3.6f, 0.45f ), vec2( 5.0f, 1.2f ) } )
    {
        CAPTURE( from.x );
        CAPTURE( from.y );
        look( from.x, from.y );
        set( wood, "scatter"_n, "impostors", MetaAny( false ) );
        const vector<u8> models = f.Draw( world );
        CHECK( f.mView.Stats().mImpostors == 0 );
        const u64 heavy = f.mView.Stats().mTriangles;
        set( wood, "scatter"_n, "impostors", MetaAny( true ) );
        const vector<u8> pictures = f.Draw( world );
        CHECK( f.mView.Stats().mImpostors > 5 );
        CHECK( f.mView.Stats().mTriangles < heavy / 50 );
        CHECK( RedOf( models ) > 0.01f );
        CHECK( RedOf( pictures ) == doctest::Approx( RedOf( models ) ).epsilon( 0.2 ) );
        CHECK( Apart( models, pictures ) < 0.02f );
    }

    // Turned to a rectangle, a tree is more than there is of it: a line goes
    // around the tree itself, and a click finds it alone.
    f.mView.SetOutlined( { wood }, Color() );
    f.Draw( world );
    CHECK( f.mView.Stats().mImpostors == 0 );
    f.mView.SetOutlined( {}, Color() );
    f.Draw( world );
    CHECK( f.mView.Stats().mImpostors > 5 );

    // Another look of its material, and so of its pictures.
    f.Rough( "red", "[ 0.02, 0.02, 0.8, 1 ]" );
    REQUIRE( f.mAssets.TryReload( *AssetPath::TryFrom( "materials/red.mat" ) ) );
    CHECK( RedOf( f.Draw( world, 12 ) ) == 0.0f );
    CHECK( f.mView.Stats().mImpostors > 5 );

    // Nearer than a texel of the picture is a pixel, they are models.
    RendererOptions options = f.mRenderer.Options();
    options.mImpostorPixels = 0.02f;
    f.mRenderer.SetOptions( options );
    f.Draw( world );
    CHECK( f.mView.Stats().mImpostors == 0 );
}

TEST_CASE( "A cut-out material is not there where its alpha is low, and neither is its shadow" )
{
    Glade f;
    const auto board = [&]( string_view more ) {
        return f.ImportMaterial(
            "materials/board.mat",
            format(
                R"({{ {} "double_sided": true, "params": {{ "roughness": 1, "base_color_map": {{ "asset": "{}" }} }} }})",
                more, f.HalfImage().ToString() ) );
    };
    // Six across, four over the ground, the sun straight above it.
    const Entity sheet = f.Child( "sheet" );
    f.mScene.Add<Transform>( sheet, Transform{ .mPosition = { 0.0f, 4.0f, 0.0f } } );
    const AssetId material = board( "" );
    f.mScene.Add<Model>( sheet, Model{ .mAsset = f.ImportModel( "models/sheet.glb", MakePlane( 6.0f ) ),
                                       .mMaterials = { material },
                                       .mTint = {} } );
    const Entity sun = f.Child( "sun" );
    f.mScene.Add<Transform>( sun, Transform{ .mRotation = cDown } );
    f.mScene.Add<DirectionalLight>( sun, DirectionalLight{ .mColor = {}, .mIntensity = 4.0f } );
    const vec2 leftFrom( 0.36f, 0.4f );
    const vec2 leftTo( 0.46f, 0.6f );
    const vec2 rightFrom( 0.54f, 0.4f );
    const vec2 rightTo( 0.64f, 0.6f );
    World world( f.mApp, std::move( f.mScene ) );
    const vector<u8> whole = f.Draw( world );
    CHECK( RedOf( whole, leftFrom, leftTo ) == 1.0f );
    CHECK( RedOf( whole, rightFrom, rightTo ) == 1.0f );

    board( R"("cutout": 0.5,)" );
    REQUIRE( f.mAssets.TryReload( *AssetPath::TryFrom( "materials/board.mat" ) ) );
    const vector<u8> cut = f.Draw( world );
    CHECK( RedOf( cut, leftFrom, leftTo ) == 0.0f );
    CHECK( RedOf( cut, rightFrom, rightTo ) == 1.0f );
    // The ground seen through it is in the sun: as bright as beside it.
    const f32 under = ColorAt( cut, cSize, static_cast<i32>( 0.41f * cSize ), cSize / 2 ).g;
    const f32 beside = ColorAt( cut, cSize, cSize / 10, cSize / 2 ).g;
    CHECK( under == doctest::Approx( beside ).epsilon( 0.05 ) );

    // From beside, under the half that is there, it is not.
    world.GetScene().Get<Transform>( f.mEye ) = Transform{ .mPosition = { 0.0f, 3.0f, 0.0f }, .mRotation = cDown };
    const vector<u8> below = f.Draw( world );
    const f32 lit = ColorAt( below, cSize, cSize / 5, cSize / 2 ).g;
    const f32 shaded = ColorAt( below, cSize, cSize * 4 / 5, cSize / 2 ).g;
    CHECK( shaded < lit * 0.9f );
}

TEST_CASE( "The wind leans what its material says sways, its top and not its foot" )
{
    Glade f;
    const AssetId reed = f.Rough( "reed", "[ 0.8, 0.02, 0.02, 1 ]", R"("sway": 1,)" );
    const Entity pole = f.Child( "pole" );
    f.mScene.Add<Transform>( pole );
    ModelAsset model = MakeBox( vec3( 0.5f, 4.0f, 0.5f ) );
    for ( ModelMesh& mesh : model.mMeshes )
        for ( ModelVertex& vertex : mesh.mVertices )
            vertex.mPosition.y += 2.0f;
    for ( auto* corner : { &model.mMin, &model.mMax } )
        corner->y += 2.0f;
    f.mScene.Add<Model>(
        pole, Model{ .mAsset = f.ImportModel( "models/pole.glb", model ), .mMaterials = { reed }, .mTint = {} } );
    f.mScene.Get<Transform>( f.mEye ) = Transform{ .mPosition = { 0.0f, 2.0f, 6.0f } };
    // Along the world's X.
    const Entity wind = f.Child( "wind" );
    f.mScene.Add<Transform>( wind, Transform{ .mRotation = { 0.0f, -1.5707963f, 0.0f } } );
    f.mScene.Add<Wind>( wind, Wind{ .mStrength = 0.6f, .mGusts = 0.0f } );
    World world( f.mApp, std::move( f.mScene ) );
    // Where the red is across the picture, in a row of it.
    const auto middleOf = [&]( const vector<u8>& pixels, f32 row ) {
        f32 sum = 0;
        f32 count = 0;
        for ( i32 x = 0; x < cSize; ++x )
            if ( const vec3 color = ColorAt( pixels, cSize, x, static_cast<i32>( row * cSize ) );
                 color.r > color.g * 1.5f )
            {
                sum += static_cast<f32>( x );
                ++count;
            }
        REQUIRE( count > 0.0f );
        return sum / count;
    };
    const vector<u8> swaying = f.Draw( world );
    const f32 foot = middleOf( swaying, 0.78f );
    CHECK( foot == doctest::Approx( cSize * 0.5f ).epsilon( 0.05 ) );
    CHECK( middleOf( swaying, 0.3f ) > foot + 3.0f );

    // The same with no sway in its file.
    f.Rough( "reed", "[ 0.8, 0.02, 0.02, 1 ]" );
    REQUIRE( f.mAssets.TryReload( *AssetPath::TryFrom( "materials/reed.mat" ) ) );
    const vector<u8> stiff = f.Draw( world );
    CHECK( middleOf( stiff, 0.3f ) == doctest::Approx( cSize * 0.5f ).epsilon( 0.03 ) );
}
#endif
