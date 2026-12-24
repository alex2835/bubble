// terrain.create, brush, hills, paint_slopes: a terrain's ground shaped and
// painted, each a step of the level it lies in; the file itself is written
// with the level.
#include "bubble/assets/terrain_asset.hpp"
#include "bubble/editing/edits.hpp"
#include "bubble/editing/terrains.hpp"
#include "bubble/import/import_file.hpp"
#include "bubble/render/terrain.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/transform.hpp"
#include "operator_helpers.hpp"

namespace bubble
{
namespace
{
using Result = expected<void, string>;

f32 NumberOr( const OperatorArgs& args, Name name, f32 otherwise )
{
    const auto numberMaybe = args.TryGet<f64>( name );
    return numberMaybe ? static_cast<f32>( *numberMaybe ) : otherwise;
}

expected<u32, string> TryLayer( const OperatorArgs& args )
{
    const auto numberMaybe = args.TryGet<f64>( "layer"_n );
    if ( not numberMaybe )
        return unexpected( format( "layer: which of the {}, from 1", cTerrainLayers ) );
    if ( *numberMaybe < 1 or *numberMaybe > cTerrainLayers )
        return unexpected( format( "layer: from 1 to {}, not {}", cTerrainLayers, *numberMaybe ) );
    return static_cast<u32>( *numberMaybe ) - 1;
}

// The entity asked for, or the active one, and the terrain it has.
expected<pair<Entity, AssetId>, string> TryTerrainArg( const Document& document, const OperatorArgs& args )
{
    const auto entityMaybe = TryTarget( document, args, "entity"_n, "entity" );
    if ( not entityMaybe )
        return unexpected( entityMaybe.error() );
    const Scene& scene = document.GetScene();
    const auto terrainMaybe = scene.TryGet<Terrain>( *entityMaybe );
    if ( not terrainMaybe )
        return unexpected( format( "{} has no terrain", Describe( scene, *entityMaybe ) ) );
    if ( not terrainMaybe->mAsset )
        return unexpected( format( "{}: terrain.asset: no .terrain chosen", Describe( scene, *entityMaybe ) ) );
    return pair<Entity, AssetId>( *entityMaybe, terrainMaybe->mAsset );
}

Result RunCreate( Workspace& workspace, const OperatorArgs& args )
{
    Document& document = Active( workspace );
    const Scene& scene = document.GetScene();
    const f32 step = NumberOr( args, "step"_n, 1.0f );
    const f32 size = NumberOr( args, "size"_n, 256.0f );
    if ( not( step > 0.0f ) or not( size > 0.0f ) )
        return unexpected( "size and step: meters, above 0"s );
    const f32 squares = round( size / step );
    if ( squares < 1.0f or squares >= static_cast<f32>( cMostTerrainSide ) )
        return unexpected( format( "size: {} meters by steps of {} is {} squares a side: from 1 to {}", size, step,
                                   squares, cMostTerrainSide - 1 ) );
    Entity parent = scene.Root();
    if ( const auto parentPathMaybe = args.TryGet<EntityPath>( "parent"_n ) )
    {
        const auto parentMaybe = TryResolveArg( document, *parentPathMaybe, "parent" );
        if ( not parentMaybe )
            return unexpected( parentMaybe.error() );
        parent = *parentMaybe;
    }
    const auto taken = [&]( const AssetPath& path ) { return workspace.GetFiles().TryRead( path ).has_value(); };
    opt<AssetPath> pathMaybe;
    if ( const auto textMaybe = args.TryGet<Text>( "path"_n ) )
    {
        const auto readMaybe = AssetPath::TryFrom( textMaybe->View() );
        if ( not readMaybe )
            return unexpected( format( "path: {}", readMaybe.error() ) );
        if ( not readMaybe->View().ends_with( cTerrainExtension ) )
            return unexpected( format( "path: a terrain's file ends in {}", cTerrainExtension ) );
        if ( taken( *readMaybe ) )
            return unexpected( format( "{} is there already", readMaybe->View() ) );
        pathMaybe = *readMaybe;
    }
    for ( int number = 1; not pathMaybe; ++number )
        if ( const auto path = *AssetPath::TryFrom( number == 1 ? "terrains/terrain.terrain"s
                                                                : format( "terrains/terrain_{}.terrain", number ) );
             not taken( path ) )
            pathMaybe = path;

    const TerrainAsset terrain = MakeTerrain( static_cast<u32>( squares ) + 1, step );
    if ( auto writtenMaybe = workspace.GetFiles().TryWrite( *pathMaybe, WriteTerrainAsset( terrain ) );
         not writtenMaybe )
        return unexpected( format( "{}: {}", pathMaybe->View(), writtenMaybe.error() ) );
    const AssetId terrainId = workspace.IdOf( *pathMaybe );
    const AssetPath importPath = ImportFileOf( *pathMaybe );
    if ( auto writtenMaybe =
             workspace.GetFiles().TryWrite( importPath, WriteImportFile( ImportFile{ .mId = terrainId } ) );
         not writtenMaybe )
        return unexpected( format( "{}: {}", importPath.View(), writtenMaybe.error() ) );
    // Seen at once, before the project's next look imports it.
    workspace.GetTerrains().Made( terrainId, terrain );

    const auto entityMaybe = TryCreateEntity( document, parent, TextOr( args, "name"_n, "terrain" ) );
    if ( not entityMaybe )
        return unexpected( entityMaybe.error() );
    for ( const Name component : { "transform"_n, "terrain"_n } )
        if ( auto addedMaybe = TryAddComponent( document, *entityMaybe, component ); not addedMaybe )
            return addedMaybe;
    if ( auto setMaybe = TrySetField( document, *entityMaybe, "terrain"_n, *FieldPath::TryParse( "asset" ),
                                      MetaAny( Value( terrainId ) ) );
         not setMaybe )
        return setMaybe;
    document.GetSelection().Select( *entityMaybe );
    return {};
}

Result RunBrush( Workspace& workspace, const OperatorArgs& args )
{
    Document& document = Active( workspace );
    const auto targetMaybe = TryTerrainArg( document, args );
    if ( not targetMaybe )
        return unexpected( targetMaybe.error() );
    const string name = args.TryGet<Name>( "tool"_n )->ToString();
    const auto toolMaybe = TryBrushTool( name );
    if ( not toolMaybe )
        return unexpected( format( "tool: raise, lower, smooth, flatten or paint, not {}", name ) );
    // In the world, as it is seen; the ground's own when it is turned or
    // larger.
    const mat4 world = ComputeWorldMatrix( document.GetScene(), targetMaybe->first );
    const vec3 place( glm::inverse( world ) * vec4( *args.TryGet<vec3>( "place"_n ), 1.0f ) );
    const f32 across = max( glm::length( vec3( world[0] ) ), 1e-6f );
    const f32 up = max( glm::length( vec3( world[1] ) ), 1e-6f );
    const bool meters = *toolMaybe == BrushTool::Raise or *toolMaybe == BrushTool::Lower;
    TerrainBrush brush{ .mTool = *toolMaybe,
                        .mPlace = vec2( place.x, place.z ),
                        .mRadius = NumberOr( args, "radius"_n, 5.0f ) / across,
                        .mAmount = NumberOr( args, "amount"_n, 0.5f ) / ( meters ? up : 1.0f ),
                        // To the height of the place given: where a stroke
                        // began.
                        .mHeight = place.y,
                        .mLayer = 0 };
    if ( *toolMaybe == BrushTool::Paint )
    {
        const auto layerMaybe = TryLayer( args );
        if ( not layerMaybe )
            return unexpected( layerMaybe.error() );
        brush.mLayer = *layerMaybe;
    }
    return TryEditTerrain(
        document, workspace.GetTerrains(), targetMaybe->second,
        [&]( TerrainAsset& terrain ) { Brush( terrain, brush ); }, "Terrain Brush" );
}

Result RunHills( Workspace& workspace, const OperatorArgs& args )
{
    Document& document = Active( workspace );
    const auto targetMaybe = TryTerrainArg( document, args );
    if ( not targetMaybe )
        return unexpected( targetMaybe.error() );
    const TerrainHills defaults;
    const TerrainHills hills{ .mHeight = NumberOr( args, "height"_n, defaults.mHeight ),
                              .mSize = NumberOr( args, "size"_n, defaults.mSize ),
                              .mRoughness = NumberOr( args, "roughness"_n, defaults.mRoughness ),
                              .mSeed = static_cast<i32>( NumberOr( args, "seed"_n, 1.0f ) ) };
    return TryEditTerrain(
        document, workspace.GetTerrains(), targetMaybe->second,
        [&]( TerrainAsset& terrain ) { MakeHills( terrain, hills ); }, "Hills" );
}

Result RunPaintSlopes( Workspace& workspace, const OperatorArgs& args )
{
    Document& document = Active( workspace );
    const auto targetMaybe = TryTerrainArg( document, args );
    if ( not targetMaybe )
        return unexpected( targetMaybe.error() );
    const auto layerMaybe = TryLayer( args );
    if ( not layerMaybe )
        return unexpected( layerMaybe.error() );
    const f32 angle = glm::radians( NumberOr( args, "angle"_n, 35.0f ) );
    return TryEditTerrain(
        document, workspace.GetTerrains(), targetMaybe->second,
        [&]( TerrainAsset& terrain ) { PaintSlopes( terrain, *layerMaybe, angle ); }, "Paint Slopes" );
}
}

void AddTerrainOperators( Operators& operators )
{
    operators.Add( Operator{ .mId = "terrain.create",
                             .mLabel = "Create Terrain",
                             .mArgs = { Arg( "parent", ValueKind::Entity ), Arg( "name", ValueKind::Text ),
                                        Arg( "path", ValueKind::Text ), Arg( "size", ValueKind::Number ),
                                        Arg( "step", ValueKind::Number ) },
                             .mEdits = true,
                             .mTryPoll = {},
                             .mTryRun = RunCreate } );
    operators.Add( Operator{ .mId = "terrain.brush",
                             .mLabel = "Terrain Brush",
                             .mArgs = { Arg( "entity", ValueKind::Entity ), Arg( "tool", ValueKind::Name, cRequired ),
                                        Arg( "place", ValueKind::Vec3, cRequired ), Arg( "radius", ValueKind::Number ),
                                        Arg( "amount", ValueKind::Number ), Arg( "layer", ValueKind::Integer ) },
                             .mEdits = true,
                             .mTryPoll = {},
                             .mTryRun = RunBrush } );
    operators.Add( Operator{ .mId = "terrain.hills",
                             .mLabel = "Hills",
                             .mArgs = { Arg( "entity", ValueKind::Entity ), Arg( "height", ValueKind::Number ),
                                        Arg( "size", ValueKind::Number ), Arg( "roughness", ValueKind::Number ),
                                        Arg( "seed", ValueKind::Integer ) },
                             .mEdits = true,
                             .mTryPoll = {},
                             .mTryRun = RunHills } );
    operators.Add(
        Operator{ .mId = "terrain.paint_slopes",
                  .mLabel = "Paint Slopes",
                  .mArgs = { Arg( "entity", ValueKind::Entity ), Arg( "layer", ValueKind::Integer, cRequired ),
                             Arg( "angle", ValueKind::Number ) },
                  .mEdits = true,
                  .mTryPoll = {},
                  .mTryRun = RunPaintSlopes } );
}
}
