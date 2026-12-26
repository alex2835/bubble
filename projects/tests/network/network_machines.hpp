#pragma once
// Several machines playing one project over a network in memory: each with
// an App, a registry and a session of its own, their worlds stepped in turn.
#include "bubble/import/import_cache.hpp"
#include "bubble/import/script_importer.hpp"
#include "bubble/network/network_module.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/scene/scene_file.hpp"
#include "bubble/scripts/script_module.hpp"
#include "bubble/types/format.hpp"
#include "bubble/world/game.hpp"
#include "bubble/world/transform.hpp"
#include "bubble/world/world.hpp"
#include "network/simulated_network.hpp"
#include "scripts/script_helpers.hpp"

namespace bubble::test
{
// The project's files, the same on every machine.
struct SharedProject
{
    hmap<string, string> mFiles;
    AssetCatalog mCatalog;

    AssetId IdOf( string_view path )
    {
        const AssetPath assetPath = *AssetPath::TryFrom( path );
        if ( not mCatalog.TryIdOf( assetPath ) )
            mCatalog.Add( AssetId::Generate(), assetPath );
        return *mCatalog.TryIdOf( assetPath );
    }

    AssetId Script( string_view path, string_view source )
    {
        mFiles[string( path )] = string( source );
        const auto importedMaybe = TryImportAsset( ProjectFiles::InMemory( mFiles ), ScriptImporter(),
                                                   *AssetPath::TryFrom( path ), IdOf( path ), Json( Json::Object() ) );
        REQUIRE_MESSAGE( importedMaybe, importedMaybe.error() );
        return IdOf( path );
    }

    // Its root networked, with a transform and that script when one is
    // given; `more`: its other components.
    AssetId Prefab( string_view path, opt<AssetId> scriptMaybe, string_view more = "" )
    {
        const string script =
            scriptMaybe ? format( R"(, "script": {{ "asset": {{ "asset": "{}" }} }})", scriptMaybe->ToString() ) : "";
        mFiles[ImportedPath( IdOf( path ), cPrefabKind ).String()] =
            format( R"({{ "version": 1, "asset": "{}", "next_id": 1, "root": {{ "id": 0, "components": {{
                        "transform": {{}}, "networked": {{}}{}{} }} }} }})",
                    IdOf( path ).ToString(), script, more );
        return IdOf( path );
    }
};

struct Machine
{
    Machine( SharedProject& project, SimulatedNetwork& network, u32 host, vector<ModuleType> more = {} )
        : mProject( project ),
          mNetwork( network ),
          mAssets( project.mCatalog,
                   AssetRegistry::AtOnce( [this]( const AssetId& assetId, string_view kind ) {
                       const auto found = mProject.mFiles.find( ImportedPath( assetId, kind ).View() );
                       if ( found == mProject.mFiles.end() )
                           return expected<string, string>( unexpected( "no such file"s ) );
                       return expected<string, string>( found->second );
                   } ),
                   mApp.GetJobs() ),
          mSession( CreateRef<NetworkSession>( NetworkSessionOptions{
              .mGame = "test",
              .mOpen = [this, host]( const UdpOptions& options ) -> expected<Scope<Datagrams>, string> {
                  return mNetwork.Open( host, options.mPort == 0 ? u16{ 40000 } : options.mPort );
              },
              .mClock = [&network] { return network.mNow; } } ) )
    {
        RegisterScriptLoader( mAssets );
        RegisterPrefabLoader( mAssets );
        mApp.AddModule( TransformModule() );
        mApp.AddModule( NetworkModule( mSession ) );
        ScriptModuleOptions scripts;
        scripts.mGlobals = [this]( LuaState& lua, World& ) {
            lua.Globals()["record"] = [this]( string text ) { mRecorded.push_back( std::move( text ) ); };
        };
        mApp.AddModule( ScriptModule( mAssets, std::move( scripts ) ) );
        for ( ModuleType& module : more )
            mApp.AddModule( std::move( module ) );
        mApp.AddModule( GameModule() );
    }

    // A world of the level made by `build` anew each time it is entered.
    void Play( const AssetId& levelId, function<void( Scene& )> build )
    {
        mBuild = std::move( build );
        Scene scene;
        mBuild( scene );
        mWorld.reset();
        mWorld = CreateScope<World>( mApp, std::move( scene ), WorldOptions{ .mLevel = levelId } );
    }

    // A frame of one step, and the level a server asked for.
    void Turn()
    {
        mApp.GetJobs().RunMainQueue();
        mWorld->Frame( 1.0 / 60.0 );
        if ( const auto levelMaybe = mWorld->Get<Game>().TakeLevelAsked() )
        {
            ++mLevels;
            Play( *levelMaybe, mBuild );
        }
    }

    Scene& GetScene() { return mWorld->GetScene(); }
    opt<Entity> TryFind( string_view path )
    {
        const auto entityMaybe = TryResolve( GetScene(), EntityPath{ *Text::TryFrom( path ) } );
        return entityMaybe ? opt<Entity>( *entityMaybe ) : nullopt;
    }
    LuaTable Self( Entity entity )
    {
        return mWorld->Get<ScriptRuntime>().Self( GetScene().Get<ScriptInstance>( entity ).mInstanceHandle );
    }
    vector<string> TakeRecorded() { return exchange( mRecorded, {} ); }

    SharedProject& mProject;
    SimulatedNetwork& mNetwork;
    App mApp{ AppOptions{ .mThreads = 1 } };
    AssetRegistry mAssets;
    Ref<NetworkSession> mSession;
    vector<string> mRecorded;
    function<void( Scene& )> mBuild;
    Scope<World> mWorld;
    u32 mLevels = 0;
};

inline void Turns( SimulatedNetwork& network, initializer_list<Machine*> machines, u32 count )
{
    for ( u32 i = 0; i < count; ++i )
    {
        network.mNow += 1.0 / 60.0;
        for ( Machine* machine : machines )
            machine->Turn();
    }
}

inline Entity AddScripted( Scene& scene, string_view name, const AssetId& script, bool networked = false )
{
    const Entity entity = CreateChild( scene, scene.Root(), *Text::TryFrom( name ) );
    scene.Add<Transform>( entity, Transform{} );
    scene.Add<Script>( entity, Script{ .mAsset = script } );
    if ( networked )
        scene.Add<Networked>( entity, Networked{} );
    return entity;
}
}
