#pragma once
#include "bubble/assets/asset_catalog.hpp"
#include "bubble/core/asset_path.hpp"
#include "bubble/core/jobs.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/types/format.hpp"
#include "bubble/types/function.hpp"
#include "bubble/types/handle.hpp"
#include "bubble/types/opt_ref.hpp"
#include "bubble/types/pointer.hpp"
#include "bubble/types/utility.hpp"

namespace bubble
{
class AssetRegistry;
class AssetEntryBase;

namespace detail
{
// One asset as one type: a source may be imported as several kinds - a
// model, its skeleton, its clips - under its one id.
struct AssetKey
{
    AssetId mId;
    type_index mType;

    friend bool operator==( const AssetKey&, const AssetKey& ) = default;
};
}
}

template <>
struct std::hash<bubble::detail::AssetKey>
{
    size_t operator()( const bubble::detail::AssetKey& key ) const
    {
        return std::hash<bubble::AssetId>{}( key.mId ) ^ ( key.mType.hash_code() * 0x9e3779b97f4a7c15ull );
    }
};

namespace bubble
{
namespace detail
{
// Where the registry finds entries, by id and type. Weak: an entry lives as
// long as its refs do, and takes itself out of the index when it goes.
struct AssetIndex
{
    hmap<AssetKey, WeakRef<AssetEntryBase>> mByKey;
};
}

enum class AssetState
{
    Loading,
    Ready,
    Failed,
};

// One asset in memory, shared by every ref to it. A reload puts the new
// version into the same entry, so refs taken before see it.
class AssetEntryBase
{
public:
    const AssetId& Id() const { return mId; }
    const AssetPath& Path() const { return mPath; }
    AssetState State() const { return mState; }
    // Why it failed; empty otherwise.
    const string& Error() const { return mError; }
    // Grows with every reload that took.
    u32 Version() const { return mVersion; }
    // The C++ type its loader makes.
    type_index Type() const { return mType; }

protected:
    friend class AssetRegistry;
    AssetEntryBase( AssetId assetId, AssetPath path, type_index type )
        : mId( assetId ),
          mPath( std::move( path ) ),
          mType( type )
    {
    }
    ~AssetEntryBase();

    AssetId mId;
    AssetPath mPath;
    type_index mType;
    AssetState mState = AssetState::Loading;
    string mError;
    u32 mVersion = 0;
    // Empty for an entry the registry does not list (an asset the catalog
    // does not have), and once the registry is gone.
    WeakRef<detail::AssetIndex> mIndex;
};

template <typename T>
class AssetEntry : public AssetEntryBase
{
public:
    AssetEntry( AssetId assetId, AssetPath path ) : AssetEntryBase( assetId, std::move( path ), typeid( T ) ) {}

private:
    friend class AssetRegistry;
    template <typename>
    friend class AssetRef;
    opt<T> mDataMaybe;
};

// What a component's runtime holds: a counted reference to an entry, which
// stays while any ref to it does. Unlike a Handle it never goes stale. TryGet()
// is empty until the asset is Ready - code checks rather than waits, because
// loading will not always finish at once. What TryGet() returns is good until
// the next reload; keep the AssetRef, not the reference.
template <typename T>
class AssetRef
{
public:
    AssetRef() = default;

    explicit operator bool() const { return mEntry != nullptr; }
    AssetState State() const { return mEntry ? mEntry->State() : AssetState::Failed; }
    bool Ready() const { return State() == AssetState::Ready; }
    OptRef<const T> TryGet() const
    {
        if ( not Ready() )
            return nullopt;
        return *mEntry->mDataMaybe;
    }
    const AssetEntryBase& Entry() const
    {
        if ( mEntry == nullptr )
            throw logic_error( "Entry() of an empty asset ref" );
        return *mEntry;
    }

    friend bool operator==( const AssetRef& a, const AssetRef& b ) { return a.mEntry == b.mEntry; }

private:
    friend class AssetRegistry;
    explicit AssetRef( Ref<AssetEntry<T>> entry ) : mEntry( std::move( entry ) ) {}
    Ref<AssetEntry<T>> mEntry;
};

using AssetListenerHandle = Handle<struct AssetListenerTag>;

// Where the importer puts what it made of an asset, under the project's
// root: .bubble/imported/<id>.<kind>. A folder whose name starts with a dot
// is not the project's, so nothing here is taken for a source.
AssetPath ImportedPath( const AssetId& assetId, string_view kind );

// Every asset of the project in memory, one entry each, by id and type; a
// path is turned into an id by the catalog. One per process, shared by its
// worlds. What it loads is what the importer made of a source - bytecode,
// not the .luau - each type read by its loader from the kind it names: one
// source may have several, a model its skeleton and clips beside it, each
// its own entry.
//
// Load reads and loads on Jobs' pool and returns at once, its ref Loading;
// the entry becomes Ready or Failed at the main thread's next turn
// (Jobs::RunMainQueue), and OnLoaded listeners hear it. Code checks State
// rather than waits: a module builds its runtime when what it needs is
// there. LoadNow does it all here and now - for the importer, tests and
// tools.
class AssetRegistry
{
public:
    // What a read hands its bytes to - at once or later, on any thread.
    using Read = function<void( expected<string, string> bytes )>;
    // Reads the bytes the importer made of an asset, of a kind: from the
    // project's import cache, from memory in tests - at once - or from fetch
    // on the web, later. Called on the pool, so it is one any thread may
    // call - and maybe after the registry has gone, as Jobs finishes the
    // loads still waiting before it goes: what it holds lives as long as
    // Jobs does.
    using ReadImported = function<void( const AssetId& assetId, string_view kind, Read read )>;
    // One that has the bytes at once.
    using ReadAtOnce = function<expected<string, string>( const AssetId& assetId, string_view kind )>;
    // Those bytes into the asset - on the pool too.
    template <typename T>
    using Loader = function<expected<T, string>( string_view bytes, const AssetPath& path )>;
    using Listener = function<void( const AssetEntryBase& entry )>;

    // The catalog and Jobs outlive the registry; the catalog may change
    // while it lives - a file that appears is found by the next Load.
    AssetRegistry( const AssetCatalog& catalog, ReadImported read, Jobs& jobs );
    AssetRegistry( const AssetRegistry& ) = delete;
    AssetRegistry& operator=( const AssetRegistry& ) = delete;
    static ReadImported AtOnce( ReadAtOnce read );
    // Reads the import cache of the project at `root` (ImportedPath).
    static ReadImported FromDirectory( OsPath root );
#ifdef __EMSCRIPTEN__
    // Fetches <base>/<ImportedPath> from where the page came from: the
    // browser's way, which never blocks. LoadNow and reloads cannot use it.
    static ReadImported FromFetch( string base );
#endif

    // `kind` is what the importer makes - "script", "texture" - and names
    // the imported file: <id>.script. One loader a type; a second is a
    // logic_error, and so is loading a type that has none.
    template <typename T>
    void RegisterLoader( string_view kind, Loader<T> load )
    {
        const auto [at, added] = mLoaders.try_emplace(
            type_index( typeid( T ) ),
            RegisteredLoader{
                string( kind ),
                [load = std::move( load )]( string_view bytes, const AssetPath& path ) -> expected<Install, string> {
                    auto assetMaybe = load( bytes, path );
                    if ( not assetMaybe )
                        return unexpected( std::move( assetMaybe.error() ) );
                    return Install( [asset = CreateRef<T>( std::move( *assetMaybe ) )]( AssetEntryBase& entry ) {
                        static_cast<AssetEntry<T>&>( entry ).mDataMaybe.emplace( std::move( *asset ) );
                    } );
                } } );
        if ( not added )
            throw logic_error( format( "AssetRegistry::RegisterLoader of {} twice", kind ) );
    }

    // The asset at `path`, or with the id, as T; the same entry when it is in
    // memory already - Loading still, perhaps. One the catalog does not
    // have, one not imported as T's kind, or one its loader refuses comes to
    // be Failed with the reason in Error(); whoever asked reports it.
    template <typename T>
    AssetRef<T> Load( const AssetPath& path )
    {
        return LoadAt<T>( path, When::Later );
    }

    template <typename T>
    AssetRef<T> Load( const AssetId& assetId )
    {
        return LoadWith<T>( assetId, When::Later );
    }

    // The same, here and now: the ref is Ready or Failed when it returns. An
    // entry that was Loading is loaded now, and what the pool makes of it
    // later goes unused. A read that does not have the bytes at once - fetch -
    // fails it, saying so.
    template <typename T>
    AssetRef<T> LoadNow( const AssetPath& path )
    {
        return LoadAt<T>( path, When::Now );
    }

    template <typename T>
    AssetRef<T> LoadNow( const AssetId& assetId )
    {
        return LoadWith<T>( assetId, When::Now );
    }

    // The asset if it is in memory - never loads.
    template <typename T>
    AssetRef<T> TryFind( const AssetPath& path ) const
    {
        const auto assetIdMaybe = mCatalog.TryIdOf( path );
        return assetIdMaybe ? TryFind<T>( *assetIdMaybe ) : AssetRef<T>();
    }

    template <typename T>
    AssetRef<T> TryFind( const AssetId& assetId ) const
    {
        return Typed<T>( TryFindEntry( assetId, typeid( T ) ) );
    }

    // An asset made in memory rather than read from the cache, under
    // `assetId`: a material's preview as it is edited, a model made in code.
    // Its entry is Ready with it - or, there already, takes it as a reload
    // would, its version moved on and its listeners told. A load of the id
    // finds it; the ref keeps it, as any does.
    template <typename T>
    AssetRef<T> Set( const AssetId& assetId, T asset )
    {
        Ref<AssetEntryBase> entry = TryFindEntry( assetId, typeid( T ) );
        const bool made = entry == nullptr;
        if ( made )
            entry = CreateRef<AssetEntry<T>>( assetId, AssetPath() );
        static_cast<AssetEntry<T>&>( *entry ).mDataMaybe.emplace( std::move( asset ) );
        Settled( entry, made, typeid( T ) );
        return Typed<T>( entry );
    }

    // How many entries are in memory.
    size_t Count() const { return mIndex->mByKey.size(); }
    // How many of them have not come yet: what a level is still waited for.
    size_t LoadingCount() const;
    const AssetCatalog& Catalog() const { return mCatalog; }

    // The asset was imported again: loads it into its entries - each type in
    // memory -, here and now, and tells the listeners. If a new version
    // fails, the old one stays and the error comes back, the others loaded
    // still. An asset nobody holds is not loaded, and nothing happens.
    expected<void, string> TryReload( const AssetPath& path );

    // An entry that was Loading is Ready or Failed: its first version came,
    // by Load, LoadNow or a reload.
    AssetListenerHandle OnLoaded( Listener listener );
    // A reload of an entry loaded before took.
    AssetListenerHandle OnChanged( Listener listener );
    void RemoveListener( AssetListenerHandle listenerHandle );

private:
    // What a load made, put into its entry on the main thread.
    using Install = function<void( AssetEntryBase& entry )>;

    struct RegisteredLoader
    {
        string mKind;
        function<expected<Install, string>( string_view bytes, const AssetPath& path )> mLoad;
    };

    enum class When : u8
    {
        Now,
        Later,
    };

    enum class Heard : u8
    {
        Loaded,
        Changed,
    };

    struct Listening
    {
        Heard mHeard = Heard::Loaded;
        Listener mListener;
    };

    // The listeners, apart from the registry: a load the pool finishes
    // after the registry went finds them gone and does nothing.
    struct Listeners
    {
        SlotMap<Listening, AssetListenerTag> mAll;
    };

    using MakeEntry = Ref<AssetEntryBase> ( * )( const AssetId&, const AssetPath& );

    template <typename T>
    static Ref<AssetEntryBase> Make( const AssetId& assetId, const AssetPath& path )
    {
        return CreateRef<AssetEntry<T>>( assetId, path );
    }

    template <typename T>
    static AssetRef<T> Typed( Ref<AssetEntryBase> entry )
    {
        if ( entry == nullptr or entry->mType != type_index( typeid( T ) ) )
            return {};
        return AssetRef<T>( static_pointer_cast<AssetEntry<T>>( std::move( entry ) ) );
    }

    // A Failed ref nobody lists: there is nothing to load it from.
    template <typename T>
    static AssetRef<T> Unknown( const AssetId& assetId, const AssetPath& path, string error )
    {
        const auto entry = CreateRef<AssetEntry<T>>( assetId, path );
        entry->mState = AssetState::Failed;
        entry->mError = std::move( error );
        return AssetRef<T>( entry );
    }

    template <typename T>
    AssetRef<T> LoadAt( const AssetPath& path, When when )
    {
        const auto assetIdMaybe = mCatalog.TryIdOf( path );
        if ( not assetIdMaybe )
            return Unknown<T>( {}, path, format( "{} is not an asset of the project", path.View() ) );
        return Typed<T>( LoadEntry( *assetIdMaybe, path, typeid( T ), &Make<T>, when ) );
    }

    template <typename T>
    AssetRef<T> LoadWith( const AssetId& assetId, When when )
    {
        const auto pathMaybe = mCatalog.TryPathOf( assetId );
        if ( not pathMaybe )
        {
            // One set from memory is known by its id alone.
            if ( Ref<AssetEntryBase> entry = TryFindEntry( assetId, typeid( T ) ) )
                return Typed<T>( std::move( entry ) );
            return Unknown<T>( assetId, {}, format( "no asset {} in the project", assetId.ToString() ) );
        }
        return Typed<T>( LoadEntry( assetId, *pathMaybe, typeid( T ), &Make<T>, when ) );
    }

    Ref<AssetEntryBase> LoadEntry( const AssetId& assetId,
                                   const AssetPath& path,
                                   type_index type,
                                   MakeEntry make,
                                   When when );
    Ref<AssetEntryBase> TryFindEntry( const AssetId& assetId, type_index type ) const;
    const RegisteredLoader& LoaderOf( const AssetEntryBase& entry ) const;
    void StartLoading( const Ref<AssetEntryBase>& entry );
    // Loads the entry here and now; whether it took.
    expected<void, string> TryLoadHere( AssetEntryBase& entry );
    static void Finish( AssetEntryBase& entry, const expected<Install, string>& loaded );
    // Set's work past the data: listed, Ready, its version and its listeners.
    void Settled( const Ref<AssetEntryBase>& entry, bool made, type_index type );
    static void Tell( const Listeners& listeners, Heard heard, const AssetEntryBase& entry );

    const AssetCatalog& mCatalog;
    ReadImported mRead;
    Jobs& mJobs;
    hmap<type_index, RegisteredLoader> mLoaders;
    // Shared with the entries, which may outlive the registry.
    Ref<detail::AssetIndex> mIndex = CreateRef<detail::AssetIndex>();
    Ref<Listeners> mListeners = CreateRef<Listeners>();
};
}
