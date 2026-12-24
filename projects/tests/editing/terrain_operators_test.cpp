// terrain.*: a terrain made with its file, brushed and undone in the level's
// history, saved with the level, and let go with it.
#include "bubble/editing/operators.hpp"
#include "bubble/editing/terrains.hpp"
#include "bubble/import/import_file.hpp"
#include "bubble/render/terrain.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
struct Fixture
{
    hmap<string, string> mFiles;
    Reflection mReflection;
    ComponentTypes mComponentTypes{ mReflection };
    Operators mOperators;
    AssetCatalog mAssets;
    Workspace mWorkspace{ mComponentTypes, ProjectFiles::InMemory( mFiles ), mAssets };
    vector<AssetId> mTold;

    Fixture()
    {
        TransformModule().mDescribe( mReflection, mComponentTypes );
        DescribeTerrain( mReflection, mComponentTypes );
        AddBuiltinOperators( mOperators );
        mWorkspace.Open();
        mWorkspace.GetTerrains().SetListener(
            [this]( const AssetId& terrainId, const TerrainAsset& ) { mTold.push_back( terrainId ); } );
    }

    expected<void, string> Run( string_view id, string_view args = "{}" )
    {
        return mOperators.TryRun( mWorkspace, id, *Json::TryParse( args ) );
    }
    void Require( string_view id, string_view args = "{}" )
    {
        const auto ranMaybe = Run( id, args );
        REQUIRE_MESSAGE( ranMaybe, ranMaybe.error() );
    }

    Document& GetDocument() { return *mWorkspace.TryActive(); }
    AssetId Ground()
    {
        const Scene& scene = GetDocument().GetScene();
        return scene.Get<Terrain>( scene.EntitiesWith<Terrain>().front() ).mAsset;
    }
    const TerrainAsset& Now() { return **mWorkspace.GetTerrains().TryOpen( Ground() ); }
    f32 HeightAt( f32 x, f32 z ) { return *Now().TryHeightAt( vec2( x, z ) ); }
    const string& File() { return mFiles.at( mAssets.TryPathOf( Ground() )->String() ); }
};
}

TEST_CASE( "terrain.create makes a flat terrain's file with its id and an entity on it" )
{
    Fixture f;
    f.Require( "terrain.create", R"({ "size": 32, "step": 0.5 })" );
    const auto pathMaybe = f.mAssets.TryPathOf( f.Ground() );
    REQUIRE( pathMaybe );
    CHECK( pathMaybe->View() == "terrains/terrain.terrain" );
    CHECK( TryParseImportFile( f.mFiles.at( "terrains/terrain.terrain.import" ) )->mId == f.Ground() );
    CHECK( f.Now().mSide == 65 );
    CHECK( f.Now().Size() == 32.0f );
    CHECK( f.mTold == vector<AssetId>{ f.Ground() } );
    CHECK_FALSE( f.mWorkspace.GetTerrains().IsDirty( f.Ground() ) );
    // It is selected: the next brush takes it.
    CHECK( f.GetDocument().GetSelection().Active() != Entity::Null );

    f.Require( "terrain.create" );
    CHECK( f.mFiles.contains( "terrains/terrain_2.terrain" ) );
    CHECK( f.Run( "terrain.create", R"({ "path": "terrains/terrain.terrain" })" ).error() ==
           "terrain.create: terrains/terrain.terrain is there already" );
    CHECK( f.Run( "terrain.create", R"({ "path": "hill.png" })" ).error() ==
           "terrain.create: path: a terrain's file ends in .terrain" );
    CHECK( f.Run( "terrain.create", R"({ "size": 9000 })" ).error() ==
           "terrain.create: size: 9000 meters by steps of 1 is 9000 squares a side: from 1 to 2048" );
}

TEST_CASE( "A brush raises, smooths and flattens where it is laid, each stroke a step undone and redone whole" )
{
    Fixture f;
    f.Require( "terrain.create", R"({ "size": 64 })" );
    // Moved up and aside: the brush is given where it is seen.
    f.Require(
        "property.set",
        R"({ "entities": [ "/terrain" ], "component": "transform", "path": "position", "value": [ 10, 2, 0 ] })" );
    f.Require( "terrain.brush", R"({ "tool": "raise", "place": [ 10, 2, 0 ], "radius": 4, "amount": 3 })" );
    CHECK( f.HeightAt( 0, 0 ) == doctest::Approx( 3.0f ) );
    CHECK( f.HeightAt( 2, 0 ) == doctest::Approx( 3.0f * 0.75f * 0.75f ) );
    CHECK( f.HeightAt( 4, 0 ) == 0.0f );
    CHECK( f.GetDocument().GetHistory().UndoLabel() == "Terrain Brush" );

    // Dabs in a group are one step, across more than one of its patches.
    History& history = f.GetDocument().GetHistory();
    history.BeginGroup( "Stroke" );
    for ( const f32 x : { 0.0f, 10.0f, 20.0f } )
        f.Require( "terrain.brush",
                   format( R"({{ "tool": "lower", "place": [ {}, 2, 0 ], "radius": 6, "amount": 1 }})", 10.0f + x ) );
    history.EndGroup();
    CHECK( f.HeightAt( 20, 0 ) == doctest::Approx( -1.0f ) );
    CHECK( f.HeightAt( 0, 0 ) == doctest::Approx( 2.0f ) );
    f.Require( "edit.undo" );
    CHECK( f.HeightAt( 20, 0 ) == 0.0f );
    CHECK( f.HeightAt( 0, 0 ) == doctest::Approx( 3.0f ) );
    f.Require( "edit.redo" );
    CHECK( f.HeightAt( 20, 0 ) == doctest::Approx( -1.0f ) );
    CHECK( f.HeightAt( 0, 0 ) == doctest::Approx( 2.0f ) );
    f.Require( "edit.undo" );

    // Smoothed, the top comes down and nothing jumps up.
    f.Require( "terrain.brush", R"({ "tool": "smooth", "place": [ 10, 2, 0 ], "radius": 8, "amount": 1 })" );
    CHECK( f.HeightAt( 0, 0 ) < 2.9f );
    CHECK( f.HeightAt( 0, 0 ) > 1.0f );
    // Flattened to the height given, which is the world's.
    f.Require( "terrain.brush", R"({ "tool": "flatten", "place": [ 10, 3, 0 ], "radius": 8, "amount": 1 })" );
    CHECK( f.HeightAt( 0, 0 ) == doctest::Approx( 1.0f ) );
    // Beside it, nothing is a step.
    const string label( history.UndoLabel() );
    f.Require( "terrain.brush", R"({ "tool": "raise", "place": [ 500, 0, 0 ], "radius": 8, "amount": 1 })" );
    CHECK( history.UndoLabel() == label );

    CHECK( f.Run( "terrain.brush", R"({ "tool": "dig", "place": [ 0, 0, 0 ] })" ).error() ==
           "terrain.brush: tool: raise, lower, smooth, flatten or paint, not dig" );
    CHECK( f.Run( "terrain.brush", R"({ "entity": "/", "tool": "raise", "place": [ 0, 0, 0 ] })" ).error() ==
           "terrain.brush: / has no terrain" );
}

TEST_CASE( "Paint covers the ground with a layer, all of it in the end; slopes are painted by their steepness" )
{
    Fixture f;
    f.Require( "terrain.create", R"({ "size": 32 })" );
    const auto sharesAt = [&]( u32 column, u32 row ) { return f.Now().mShares[f.Now().At( column, row )]; };
    f.Require( "terrain.brush",
               R"({ "tool": "paint", "layer": 3, "place": [ 0, 0, 0 ], "radius": 5, "amount": 0.5 })" );
    const TerrainShares half = sharesAt( 16, 16 );
    CHECK( half[2] == doctest::Approx( 128 ).epsilon( 0.02 ) );
    CHECK( half[0] + half[1] + half[2] + half[3] == 255 );
    CHECK( sharesAt( 0, 0 ) == TerrainShares{ 255, 0, 0, 0 } );
    // However light, it covers in the end.
    for ( int dab = 0; dab < 300; ++dab )
        f.Require( "terrain.brush",
                   R"({ "tool": "paint", "layer": 3, "place": [ 0, 0, 0 ], "radius": 5, "amount": 0.02 })" );
    CHECK( sharesAt( 16, 16 ) == TerrainShares{ 0, 0, 255, 0 } );
    CHECK( f.Run( "terrain.brush", R"({ "tool": "paint", "place": [ 0, 0, 0 ] })" ).error() ==
           "terrain.brush: layer: which of the 4, from 1" );
    CHECK( f.Run( "terrain.brush", R"({ "tool": "paint", "layer": 5, "place": [ 0, 0, 0 ] })" ).error() ==
           "terrain.brush: layer: from 1 to 4, not 5" );

    // A steep cone: rock on its side, none on the flat.
    f.Require( "terrain.brush", R"({ "tool": "raise", "place": [ 8, 0, 8 ], "radius": 6, "amount": 12 })" );
    f.Require( "terrain.paint_slopes", R"({ "layer": 4, "angle": 40 })" );
    CHECK( sharesAt( 27, 24 )[3] == 255 );
    CHECK( sharesAt( 2, 2 )[3] == 0 );
}

TEST_CASE( "Hills are as high as asked, the same for the same seed" )
{
    Fixture f;
    f.Require( "terrain.create", R"({ "size": 128 })" );
    f.Require( "terrain.hills", R"({ "height": 12, "size": 40, "seed": 3 })" );
    const TerrainAsset hills = f.Now();
    CHECK( ranges::min( hills.mHeights ) == doctest::Approx( 0.0f ) );
    CHECK( ranges::max( hills.mHeights ) == doctest::Approx( 12.0f ) );
    // Ground, not noise: a meter aside it is much the same.
    f32 steepest = 0;
    for ( u32 at = 0; at < 128; ++at )
        steepest = max( steepest, abs( hills.mHeights[hills.At( at, 64 )] - hills.mHeights[hills.At( at + 1, 64 )] ) );
    CHECK( steepest < 3.0f );
    f.Require( "terrain.hills", R"({ "height": 12, "size": 40, "seed": 4 })" );
    CHECK( f.Now() != hills );
    f.Require( "terrain.hills", R"({ "height": 12, "size": 40, "seed": 3 })" );
    CHECK( f.Now() == hills );
}

TEST_CASE( "The ground is saved with its level, and goes back to its file when the level is closed unsaved" )
{
    Fixture f;
    f.Require( "terrain.create", R"({ "size": 16 })" );
    f.Require( "document.save", R"({ "path": "levels/a.scene" })" );
    const string flat = f.File();
    f.Require( "terrain.brush", R"({ "tool": "raise", "place": [ 0, 0, 0 ], "amount": 2 })" );
    CHECK( f.GetDocument().IsDirty() );
    CHECK( f.File() == flat );
    f.Require( "document.save" );
    CHECK( f.File() != flat );
    CHECK( *TryReadTerrainAsset( f.File() ) == f.Now() );
    CHECK_FALSE( f.GetDocument().IsDirty() );

    const AssetId ground = f.Ground();
    f.Require( "terrain.brush", R"({ "tool": "raise", "place": [ 0, 0, 0 ], "amount": 5 })" );
    f.mTold.clear();
    CHECK_FALSE( f.Run( "document.close" ) );
    f.Require( "document.close", R"({ "discard": true })" );
    CHECK( f.mTold == vector<AssetId>{ ground } );
    CHECK( *( *f.mWorkspace.GetTerrains().TryOpen( ground ) )->TryHeightAt( vec2( 0.0f ) ) == doctest::Approx( 2.0f ) );
}
