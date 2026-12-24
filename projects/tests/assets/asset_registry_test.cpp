// The asset registry: one entry per asset, found through the catalog and
// read from what the importer made of it, loaded on Jobs' pool or here and
// now, refs to entries, reloads into the same entry.
#include "bubble/assets/asset_registry.hpp"
#include "bubble/core/log.hpp"
#include "bubble/core/utf8.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/types/filesystem.hpp"
#include "bubble/types/stream.hpp"
#include "bubble/types/thread.hpp"
#include <doctest.h>

using namespace bubble;

namespace
{
struct TextAsset
{
    string mText;
};

struct NumberAsset
{
    int mValue = 0;
};

// A catalog, the import cache in memory - by the path an imported file has -
// a "text" loader that refuses "broken", and a "number" one.
struct Project
{
    hmap<string, string> mImported;
    AssetCatalog mCatalog;
    Jobs mJobs;
    AssetRegistry mAssets{ mCatalog, AssetRegistry::AtOnce( [this]( const AssetId& assetId, string_view kind ) {
                               const auto found = mImported.find( ImportedPath( assetId, kind ).View() );
                               if ( found == mImported.end() )
                                   return expected<string, string>( unexpected( "no such file"s ) );
                               return expected<string, string>( found->second );
                           } ),
                           mJobs };

    // Everything on the main thread unless a test asks for threads.
    explicit Project( u32 threads = 1 ) : mJobs( threads )

    {
        mAssets.RegisterLoader<TextAsset>( "text", []( string_view bytes, const AssetPath& ) {
            if ( bytes == "broken" )
                return expected<TextAsset, string>( unexpected( "cannot read it"s ) );
            return expected<TextAsset, string>( TextAsset{ string( bytes ) } );
        } );
        mAssets.RegisterLoader<NumberAsset>( "number", []( string_view bytes, const AssetPath& ) {
            return expected<NumberAsset, string>( NumberAsset{ static_cast<int>( bytes.size() ) } );
        } );
    }

    // An asset of the project, in the catalog as a scan would put it, and
    // imported as `kind` with `bytes` - again, if it was.
    AssetId Add( string_view path, string_view bytes, string_view kind = "text" )
    {
        const AssetId assetId = Catalog( path );
        mImported[ImportedPath( assetId, kind ).String()] = string( bytes );
        return assetId;
    }

    // In the catalog, never imported.
    AssetId Catalog( string_view path )
    {
        const AssetPath assetPath = *AssetPath::TryFrom( path );
        if ( const auto assetIdMaybe = mCatalog.TryIdOf( assetPath ) )
            return *assetIdMaybe;
        const AssetId assetId = AssetId::Generate();
        mCatalog.Add( assetId, assetPath );
        return assetId;
    }

    // Here and now.
    template <typename T = TextAsset>
    AssetRef<T> Load( string_view path )
    {
        return mAssets.LoadNow<T>( *AssetPath::TryFrom( path ) );
    }

    // Runs the main thread's turns until `ref` is not Loading, or gives up
    // after a good while.
    template <typename T>
    void Await( const AssetRef<T>& ref )
    {
        for ( u32 i = 0; i < 5000 and ref.State() == AssetState::Loading; ++i )
        {
            mJobs.RunMainQueue();
            this_thread::sleep_for( chrono::milliseconds( 1 ) );
        }
    }
};
}

TEST_CASE( "A loaded asset is Ready, and the same path is the same entry" )
{
    Project project;
    const AssetId helloId = project.Add( "notes/hello.txt", "hello" );
    const auto hello = project.Load( "notes/hello.txt" );
    REQUIRE( hello.Ready() );
    CHECK( hello.TryGet()->mText == "hello" );
    CHECK( hello.Entry().Path().View() == "notes/hello.txt" );
    CHECK( hello.Entry().Id() == helloId );
    CHECK( project.Load( "notes/hello.txt" ) == hello );
    // By id, the same entry.
    CHECK( project.mAssets.LoadNow<TextAsset>( helloId ) == hello );

    // TryFind never loads, by path or by id.
    CHECK( project.mAssets.TryFind<TextAsset>( *AssetPath::TryFrom( "notes/hello.txt" ) ) == hello );
    CHECK( project.mAssets.TryFind<TextAsset>( hello.Entry().Id() ) == hello );
    project.Add( "notes/other.txt", "other" );
    CHECK_FALSE( project.mAssets.TryFind<TextAsset>( *AssetPath::TryFrom( "notes/other.txt" ) ) );
    // Nor finds an asset as another kind.
    CHECK_FALSE( project.mAssets.TryFind<NumberAsset>( *AssetPath::TryFrom( "notes/hello.txt" ) ) );
}

TEST_CASE( "An asset that cannot load fails with the reason" )
{
    Project project;
    project.Add( "bad.txt", "broken" );
    project.Add( "count.num", "123", "number" );
    project.Catalog( "missing.txt" );
    const auto missing = project.Load( "missing.txt" );
    CHECK( missing.State() == AssetState::Failed );
    CHECK( missing.Entry().Error() == "no imported text: no such file" );
    CHECK_FALSE( missing.TryGet() );

    CHECK( project.Load( "bad.txt" ).Entry().Error() == "cannot read it" );
    // Imported as another kind: none of this kind.
    CHECK( project.Load( "count.num" ).Entry().Error() == "no imported text: no such file" );
    CHECK( project.Load<NumberAsset>( "count.num" ).TryGet()->mValue == 3 );

    // Not in the catalog, by path or by id: nothing to load, and nothing kept.
    const auto stray = project.Load( "stray.txt" );
    CHECK( stray.Entry().Error() == "stray.txt is not an asset of the project" );
    const AssetId unknown = AssetId::Generate();
    CHECK( project.mAssets.LoadNow<TextAsset>( unknown ).Entry().Error() ==
           "no asset " + unknown.ToString() + " in the project" );
    CHECK_FALSE( project.mAssets.TryFind<TextAsset>( *AssetPath::TryFrom( "stray.txt" ) ) );

    // A file in memory as one kind, asked for as another.
    project.Add( "notes.txt", "x" );
    const auto text = project.Load( "notes.txt" );
    const auto asNumber = project.Load<NumberAsset>( "notes.txt" );
    CHECK( asNumber.State() == AssetState::Failed );
    CHECK( text.Ready() );
}

TEST_CASE( "A reload puts the new version into the same entry and tells the listeners" )
{
    Project project;
    project.Add( "a.txt", "first" );
    const auto a = project.Load( "a.txt" );
    vector<string> heard;
    const auto listener =
        project.mAssets.OnChanged( [&]( const AssetEntryBase& entry ) { heard.push_back( entry.Path().String() ); } );

    project.Add( "a.txt", "second" );
    REQUIRE( project.mAssets.TryReload( *AssetPath::TryFrom( "a.txt" ) ) );
    CHECK( a.TryGet()->mText == "second" );
    CHECK( a.Entry().Version() == 1 );
    CHECK( heard == vector<string>{ "a.txt" } );

    // A failed reload keeps the version it had and tells nobody.
    project.Add( "a.txt", "broken" );
    CHECK_FALSE( project.mAssets.TryReload( *AssetPath::TryFrom( "a.txt" ) ) );
    CHECK( a.TryGet()->mText == "second" );
    CHECK( heard.size() == 1 );

    // A file nobody holds is not reloaded.
    project.Add( "b.txt", "b" );
    CHECK( project.mAssets.TryReload( *AssetPath::TryFrom( "b.txt" ) ) );
    CHECK( heard.size() == 1 );

    project.mAssets.RemoveListener( listener );
    project.Add( "a.txt", "third" );
    REQUIRE( project.mAssets.TryReload( *AssetPath::TryFrom( "a.txt" ) ) );
    CHECK( heard.size() == 1 );
}

TEST_CASE( "An entry lives as long as a ref to it" )
{
    Project project;
    const AssetId aId = project.Add( "a.txt", "a" );
    {
        const auto a = project.Load( "a.txt" );
        const auto copy = a;
        // As another kind it is an entry of its own, failed here: nothing
        // was imported as that kind.
        const auto other = project.Load<NumberAsset>( "a.txt" );
        REQUIRE( project.mAssets.TryFind<TextAsset>( *AssetPath::TryFrom( "a.txt" ) ) );
        CHECK( other.Entry().Error() == "no imported number: no such file" );
        CHECK( project.mAssets.Count() == 2 );
    }
    CHECK_FALSE( project.mAssets.TryFind<TextAsset>( *AssetPath::TryFrom( "a.txt" ) ) );
    CHECK_FALSE( project.mAssets.TryFind<TextAsset>( aId ) );
    // Its entries went with it.
    CHECK( project.mAssets.Count() == 0 );

    // Loaded again, it is a new entry.
    const auto again = project.Load( "a.txt" );
    CHECK( again.Ready() );
    CHECK( project.mAssets.Count() == 1 );
}

TEST_CASE( "An asset ref may outlive the registry" )
{
    AssetRef<TextAsset> kept;
    {
        Project project;
        project.Add( "a.txt", "a" );
        kept = project.Load( "a.txt" );
    }
    CHECK( kept.TryGet()->mText == "a" );
}

TEST_CASE( "An empty asset ref has no entry to ask" )
{
    const AssetRef<TextAsset> empty;
    CHECK_FALSE( empty );
    CHECK( empty.State() == AssetState::Failed );
    CHECK_FALSE( empty.TryGet() );
    CHECK_THROWS_WITH_AS( empty.Entry(), "Entry() of an empty asset ref", logic_error );
}

TEST_CASE( "A new asset id is random, written as 32 hex digits and read back" )
{
    const AssetId id = AssetId::Generate();
    CHECK( id );
    CHECK( id != AssetId::Generate() );
    CHECK( id.ToString().size() == 32 );
    CHECK( AssetId::TryParse( id.ToString() ) == id );
    CHECK_FALSE( AssetId::TryParse( "not an id" ) );
    CHECK_FALSE( AssetId::TryParse( string( 32, 'g' ) ) );
}

TEST_CASE( "An asset id is read only as 32 lowercase hex digits" )
{
    // An id of all zeros is the same id as "no asset", and a file may hold it.
    CHECK( AssetId{}.ToString() == string( 32, '0' ) );
    const auto zeroMaybe = AssetId::TryParse( string( 32, '0' ) );
    REQUIRE( zeroMaybe );
    CHECK( *zeroMaybe == AssetId{} );
    CHECK_FALSE( *zeroMaybe );
    // Only lowercase hex, and only 32 of it: a GUID written the usual way, with
    // capitals, hyphens or spaces, is not an id.
    CHECK_FALSE( AssetId::TryParse( string( 31, '0' ) ) );
    CHECK_FALSE( AssetId::TryParse( string( 33, '0' ) ) );
    CHECK_FALSE( AssetId::TryParse( string( 32, '0' ) + " " ) );
    CHECK( AssetId::TryParse( string( 16, '0' ) + "abcdef0123456789" ) );
    CHECK_FALSE( AssetId::TryParse( "0123456789ABCDEF0123456789ABCDEF" ) );
    CHECK_FALSE( AssetId::TryParse( "0123456789abcdef0123456789abcdeg" ) );
}

TEST_CASE( "A file that would not load is kept in memory and says the same reason again" )
{
    Project project;
    const AssetId laterId = project.Catalog( "later.txt" );
    const auto missing = project.Load( "later.txt" );
    CHECK( missing.State() == AssetState::Failed );
    // A failed entry is an entry: it is listed, counted, and found by both keys.
    CHECK( project.mAssets.Count() == 1 );
    CHECK( project.mAssets.TryFind<TextAsset>( *AssetPath::TryFrom( "later.txt" ) ) == missing );
    CHECK( project.mAssets.TryFind<TextAsset>( laterId ) == missing );

    // The file appears. Loading is not looked at again: the entry that failed is
    // still the one in memory, and it keeps its old reason.
    project.Add( "later.txt", "here" );
    const auto again = project.Load( "later.txt" );
    CHECK( again == missing );
    CHECK_FALSE( again.Ready() );
    CHECK( again.Entry().Error() == "no imported text: no such file" );
    // A reload is what notices: the same entry takes the file and becomes Ready.
    REQUIRE( project.mAssets.TryReload( *AssetPath::TryFrom( "later.txt" ) ) );
    CHECK( missing.Ready() );
    CHECK( missing.TryGet()->mText == "here" );
    CHECK( missing.Entry().Version() == 1 );
    CHECK( missing.Entry().Error().empty() );
    // And when the last ref goes, the count goes with it.
    project.Catalog( "gone.txt" );
    {
        const auto once = project.Load( "gone.txt" );
        CHECK( project.mAssets.Count() == 2 );
    }
    CHECK( project.mAssets.Count() == 1 );
    CHECK_FALSE( project.mAssets.TryFind<TextAsset>( *AssetPath::TryFrom( "gone.txt" ) ) );
}

TEST_CASE( "An asset set from memory is Ready under its id, loads find it, and setting it again is a reload" )
{
    Project project;
    const AssetId assetId = AssetId::Generate();
    vector<string> heard;
    const auto loaded = project.mAssets.OnLoaded( [&]( const AssetEntryBase& ) { heard.push_back( "loaded" ); } );
    const auto changed = project.mAssets.OnChanged( [&]( const AssetEntryBase& ) { heard.push_back( "changed" ); } );

    const AssetRef<TextAsset> set = project.mAssets.Set( assetId, TextAsset{ "first" } );
    CHECK( set.Ready() );
    CHECK( set.Entry().Path().View() == "" );
    // No path in the catalog, and still the same entry.
    const AssetRef<TextAsset> loadedRef = project.mAssets.Load<TextAsset>( assetId );
    CHECK( loadedRef.Ready() );
    CHECK( &loadedRef.Entry() == &set.Entry() );
    CHECK( project.mAssets.LoadNow<TextAsset>( assetId ).TryGet()->mText == "first" );

    project.mAssets.Set( assetId, TextAsset{ "second" } );
    CHECK( loadedRef.TryGet()->mText == "second" );
    CHECK( loadedRef.Entry().Version() == 1 );
    CHECK( heard == vector<string>{ "loaded", "changed" } );
    project.mAssets.RemoveListener( loaded );
    project.mAssets.RemoveListener( changed );

    // Another id the catalog does not have is still no asset.
    const AssetId otherId = AssetId::Generate();
    CHECK( project.mAssets.Load<TextAsset>( otherId ).Entry().Error() ==
           format( "no asset {} in the project", otherId.ToString() ) );
}

TEST_CASE( "One source imported as two kinds is two entries, reloaded together" )
{
    // A model and its skeleton, say: one id, a file of each kind.
    Project project;
    project.Add( "a.txt", "first" );
    project.Add( "a.txt", "12", "number" );
    const auto text = project.Load( "a.txt" );
    const auto number = project.Load<NumberAsset>( "a.txt" );
    CHECK( text.TryGet()->mText == "first" );
    CHECK( number.TryGet()->mValue == 2 );
    CHECK( number.Entry().Id() == text.Entry().Id() );
    CHECK( project.mAssets.Count() == 2 );
    CHECK( project.mAssets.TryFind<NumberAsset>( *AssetPath::TryFrom( "a.txt" ) ) == number );
    CHECK( project.mAssets.TryFind<TextAsset>( *AssetPath::TryFrom( "a.txt" ) ) == text );

    // Imported again: both take their new versions, the listeners hearing
    // each, in the order of their kinds.
    vector<string> heard;
    project.mAssets.OnChanged( [&]( const AssetEntryBase& entry ) {
        heard.push_back( entry.Type() == typeid( TextAsset ) ? "text" : "number" );
    } );
    project.Add( "a.txt", "second" );
    project.Add( "a.txt", "1234", "number" );
    REQUIRE( project.mAssets.TryReload( *AssetPath::TryFrom( "a.txt" ) ) );
    CHECK( text.TryGet()->mText == "second" );
    CHECK( number.TryGet()->mValue == 4 );
    CHECK( heard == vector<string>{ "number", "text" } );

    // One that fails keeps its old version and says why; the other loads.
    project.Add( "a.txt", "broken" );
    project.Add( "a.txt", "123456", "number" );
    const auto reloaded = project.mAssets.TryReload( *AssetPath::TryFrom( "a.txt" ) );
    REQUIRE_FALSE( reloaded );
    CHECK( reloaded.error() == "cannot read it" );
    CHECK( text.TryGet()->mText == "second" );
    CHECK( number.TryGet()->mValue == 6 );
    // A file with nothing in it loads as empty text.
    project.Add( "empty.txt", "" );
    CHECK( project.Load( "empty.txt" ).TryGet()->mText == "" );
}

TEST_CASE( "Two spellings of one path are two assets the registry does not connect" )
{
    Project project;
    project.Add( "notes/hello.txt", "one" );
    project.Add( "Notes/Hello.txt", "one" );
    const auto lower = project.Load( "notes/hello.txt" );
    const auto mixed = project.Load( "Notes/Hello.txt" );
    // On Windows and on a web fetch these are the same file read twice: two
    // entries, two ids, two imports, and a reload of one leaves the other alone.
    CHECK( lower.Ready() );
    CHECK( mixed.Ready() );
    CHECK( lower != mixed );
    CHECK( lower.Entry().Id() != mixed.Entry().Id() );
    CHECK( project.mAssets.Count() == 2 );
    vector<string> heard;
    project.mAssets.OnChanged( [&]( const AssetEntryBase& entry ) { heard.push_back( entry.Path().String() ); } );
    project.Add( "notes/hello.txt", "two" );
    REQUIRE( project.mAssets.TryReload( *AssetPath::TryFrom( "notes/hello.txt" ) ) );
    CHECK( heard == vector<string>{ "notes/hello.txt" } );
    CHECK( mixed.TryGet()->mText == "one" );
    // Found by id is the entry of that spelling, not the other one.
    CHECK( project.mAssets.TryFind<TextAsset>( mixed.Entry().Id() ) == mixed );
}

TEST_CASE( "A listener added while the listeners run starts hearing the reload after" )
{
    Project project;
    project.Add( "a.txt", "a" );
    // The ref is kept: with nothing holding the entry, there is nothing to
    // reload and no listener has anything to hear.
    const auto kept = project.Load( "a.txt" );
    CHECK( kept.Ready() );
    vector<string> heard;
    AssetListenerHandle second;
    project.mAssets.OnChanged( [&]( const AssetEntryBase& ) {
        heard.push_back( "first" );
        if ( not second )
            second = project.mAssets.OnChanged( [&]( const AssetEntryBase& ) { heard.push_back( "second" ); } );
    } );

    // The listeners were listed before any of them ran, so the one the first
    // added speaks only to the next reload.
    project.Add( "a.txt", "b" );
    REQUIRE( project.mAssets.TryReload( *AssetPath::TryFrom( "a.txt" ) ) );
    CHECK( heard == vector<string>{ "first" } );
    REQUIRE( project.mAssets.TryReload( *AssetPath::TryFrom( "a.txt" ) ) );
    CHECK( heard == vector<string>{ "first", "first", "second" } );

    // A listener may take itself off from inside itself: it was already copied.
    AssetListenerHandle handle;
    handle = project.mAssets.OnChanged( [&]( const AssetEntryBase& ) {
        heard.push_back( "once" );
        project.mAssets.RemoveListener( handle );
    } );
    REQUIRE( project.mAssets.TryReload( *AssetPath::TryFrom( "a.txt" ) ) );
    CHECK( heard.back() == "once" );
    CHECK( heard == vector<string>{ "first", "first", "second", "first", "second", "once" } );
    REQUIRE( project.mAssets.TryReload( *AssetPath::TryFrom( "a.txt" ) ) );
    CHECK( heard.back() == "second" );
    CHECK( heard.size() == 8 );
    // A reload nobody listens to is still a reload, and the version grows.
    const auto entry = project.mAssets.TryFind<TextAsset>( *AssetPath::TryFrom( "a.txt" ) );
    CHECK( entry.Entry().Version() == 4 );
}

TEST_CASE( "The registry reads a project's import cache, names in any script included" )
{
    const auto root = fs::temp_directory_path() / PathFromUtf8( "bubble_assets_проект" );
    AssetCatalog catalog;
    const AssetId id = AssetId::Generate();
    catalog.Add( id, *AssetPath::TryFrom( "заметки/привет.txt" ) );
    CHECK( ImportedPath( id, "text" ).View() == ".bubble/imported/" + id.ToString() + ".text" );
    const OsPath imported = ImportedPath( id, "text" ).ToOsPath( root );
    fs::create_directories( imported.parent_path() );
    ofstream( imported, ios::binary ) << "привет";

    Jobs jobs( 1 );
    AssetRegistry assets( catalog, AssetRegistry::FromDirectory( root ), jobs );
    assets.RegisterLoader<TextAsset>( "text", []( string_view bytes, const AssetPath& ) {
        return expected<TextAsset, string>( TextAsset{ string( bytes ) } );
    } );
    const auto text = assets.LoadNow<TextAsset>( *AssetPath::TryFrom( "заметки/привет.txt" ) );
    REQUIRE( text.Ready() );
    CHECK( text.TryGet()->mText == "привет" );
    fs::remove_all( root );
}

TEST_CASE( "A type has one loader, and a type with none is a bug" )
{
    Project project;
    CHECK_THROWS_AS( project.mAssets.RegisterLoader<TextAsset>(
                         "text", []( string_view, const AssetPath& ) { return expected<TextAsset, string>(); } ),
                     logic_error );
    struct Unloaded
    {
    };
    project.Add( "a.txt", "a" );
    CHECK_THROWS_AS( project.Load<Unloaded>( "a.txt" ), logic_error );
}

TEST_CASE( "Load reads on the pool, and the entry is Ready at the main thread's turn, its listeners told" )
{
    Project project( 2 );
    project.Add( "a.txt", "a" );
    project.Add( "bad.txt", "broken" );
    vector<string> heard;
    project.mAssets.OnLoaded( [&]( const AssetEntryBase& entry ) {
        heard.push_back(
            format( "{} {}", entry.Path().View(), entry.State() == AssetState::Ready ? "ready" : "failed" ) );
    } );

    const auto a = project.mAssets.Load<TextAsset>( *AssetPath::TryFrom( "a.txt" ) );
    const auto bad = project.mAssets.Load<TextAsset>( *AssetPath::TryFrom( "bad.txt" ) );
    CHECK( a.State() == AssetState::Loading );
    CHECK_FALSE( a.TryGet() );
    // Asked again while it loads: the same entry, loaded once.
    CHECK( project.mAssets.Load<TextAsset>( *AssetPath::TryFrom( "a.txt" ) ) == a );
    CHECK( project.mAssets.LoadingCount() == 2 );
    project.Await( a );
    project.Await( bad );
    CHECK( project.mAssets.LoadingCount() == 0 );
    REQUIRE( a.Ready() );
    CHECK( a.TryGet()->mText == "a" );
    CHECK( bad.Entry().Error() == "cannot read it" );
    ranges::sort( heard );
    CHECK( heard == vector<string>{ "a.txt ready", "bad.txt failed" } );
}

TEST_CASE( "LoadNow finishes an entry the pool is loading, and what the pool makes of it goes unused" )
{
    // One thread: the pool's work waits for the main queue, so the order is
    // the test's.
    Project project;
    project.Add( "a.txt", "first" );
    vector<string> heard;
    project.mAssets.OnLoaded( [&]( const AssetEntryBase& entry ) { heard.push_back( entry.Path().String() ); } );
    const auto later = project.mAssets.Load<TextAsset>( *AssetPath::TryFrom( "a.txt" ) );
    CHECK( later.State() == AssetState::Loading );
    project.Add( "a.txt", "second" );
    const auto now = project.Load( "a.txt" );
    CHECK( now == later );
    CHECK( now.TryGet()->mText == "second" );
    CHECK( heard == vector<string>{ "a.txt" } );
    // The pool read "second" too, but the entry is not Loading any more.
    project.Add( "a.txt", "third" );
    project.mJobs.RunMainQueue();
    CHECK( now.TryGet()->mText == "second" );
    CHECK( heard.size() == 1 );
    // A fresh LoadNow was never Loading: nobody is told.
    project.Add( "b.txt", "b" );
    CHECK( project.Load( "b.txt" ).Ready() );
    CHECK( heard.size() == 1 );
}

TEST_CASE( "A load nobody waits for any more, or whose registry went, comes to nothing" )
{
    Project project;
    project.Add( "a.txt", "a" );
    {
        const auto dropped = project.mAssets.Load<TextAsset>( *AssetPath::TryFrom( "a.txt" ) );
    }
    project.mJobs.RunMainQueue();
    CHECK( project.mAssets.Count() == 0 );

    Jobs jobs( 1 );
    AssetRef<TextAsset> kept;
    {
        AssetRegistry assets( project.mCatalog, AssetRegistry::AtOnce( []( const AssetId&, string_view ) {
                                  return expected<string, string>( "x" );
                              } ),
                              jobs );
        assets.RegisterLoader<TextAsset>( "text", []( string_view bytes, const AssetPath& ) {
            return expected<TextAsset, string>( TextAsset{ string( bytes ) } );
        } );
        kept = assets.Load<TextAsset>( *AssetPath::TryFrom( "a.txt" ) );
    }
    jobs.RunMainQueue();
    CHECK( kept.State() == AssetState::Loading );
}

TEST_CASE( "A read that hands its bytes over later, as a fetch does, finishes the load when they come" )
{
    Jobs jobs( 1 );
    AssetCatalog catalog;
    for ( const string_view path : { "a.txt", "b.txt", "c.txt" } )
        catalog.Add( AssetId::Generate(), *AssetPath::TryFrom( path ) );
    vector<AssetRegistry::Read> waiting;
    AssetRegistry assets(
        catalog,
        [&]( const AssetId&, string_view, AssetRegistry::Read read ) { waiting.push_back( std::move( read ) ); },
        jobs );
    assets.RegisterLoader<TextAsset>( "text", []( string_view bytes, const AssetPath& ) {
        return expected<TextAsset, string>( TextAsset{ string( bytes ) } );
    } );

    const auto a = assets.Load<TextAsset>( *AssetPath::TryFrom( "a.txt" ) );
    jobs.RunMainQueue();
    REQUIRE( waiting.size() == 1 );
    CHECK( a.State() == AssetState::Loading );
    waiting[0]( "late" );
    // Loaded where it was handed over, finished at the main thread's turn.
    CHECK( a.State() == AssetState::Loading );
    jobs.RunMainQueue();
    REQUIRE( a.Ready() );
    CHECK( a.TryGet()->mText == "late" );

    // One that fails says how.
    const auto c = assets.Load<TextAsset>( *AssetPath::TryFrom( "c.txt" ) );
    jobs.RunMainQueue();
    waiting.back()( unexpected( "fetch answered 404 Not Found"s ) );
    jobs.RunMainQueue();
    CHECK( c.Entry().Error() == "no imported text: fetch answered 404 Not Found" );

    // LoadNow cannot wait for such a read, and what it hands over later goes
    // nowhere.
    const auto b = assets.LoadNow<TextAsset>( *AssetPath::TryFrom( "b.txt" ) );
    CHECK( b.Entry().Error() == "no imported text: it is read later than now - LoadNow and reloads read at once" );
    waiting.back()( "too late" );
    jobs.RunMainQueue();
    CHECK( b.State() == AssetState::Failed );
}
