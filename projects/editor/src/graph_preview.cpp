#include "bubble/editor/graph_preview.hpp"
#include "bubble/animation/animation.hpp"
#include "bubble/animation/animation_assets.hpp"
#include "bubble/editor/editor_camera.hpp"
#include "bubble/render/render_scene.hpp"
#include "bubble/scene/hierarchy.hpp"
#include "bubble/types/algorithm.hpp"
#include "bubble/world/transform.hpp"

namespace bubble
{
namespace
{
vector<AssetPath> ModelsWithClips( const EditorProject& project )
{
    vector<AssetPath> models;
    for ( const AssetPath& path : project.GetCatalog().Paths() )
        if ( project.Makes( path, cClipsKind ) )
            models.push_back( path );
    ranges::sort( models, []( const AssetPath& a, const AssetPath& b ) { return a.View() < b.View(); } );
    return models;
}

// Every clip a graph names, its layers' too.
void ClipsIn( const Json& part, hset<string>& clips )
{
    if ( const auto listMaybe = part.TryAs<Json::Array>() )
        for ( const Json& element : *listMaybe )
            ClipsIn( element, clips );
    const auto objectMaybe = part.TryAs<Json::Object>();
    if ( not objectMaybe )
        return;
    for ( const Json::Member& member : *objectMaybe )
    {
        const auto pointsMaybe = member.mKey == "points" ? member.mValue.TryAs<Json::Array>() : nullopt;
        if ( const auto clipMaybe = member.mKey == "clip" ? member.mValue.TryAs<string>() : nullopt )
            clips.insert( *clipMaybe );
        else if ( not pointsMaybe )
            ClipsIn( member.mValue, clips );
        else
            for ( const Json& point : *pointsMaybe )
                if ( const auto partsMaybe = point.TryAs<Json::Array>(); partsMaybe and not partsMaybe->empty() )
                    if ( const auto nameMaybe = partsMaybe->front().TryAs<string>() )
                        clips.insert( *nameMaybe );
    }
}

// The model that has most of a graph's clips, the first by path of those alike.
opt<AssetPath> TryFitting( const EditorProject& project, const DataDocument& graph )
{
    hset<string> wanted;
    ClipsIn( graph.GetData(), wanted );
    opt<AssetPath> bestMaybe;
    i64 most = -1;
    for ( const AssetPath& path : ModelsWithClips( project ) )
    {
        const vector<string> clips = project.ClipNames( path );
        const i64 has = ranges::count_if( clips, [&]( const string& clip ) { return wanted.contains( clip ); } );
        if ( has <= most )
            continue;
        most = has;
        bestMaybe = path;
    }
    return bestMaybe;
}

// Which entity of the scene shown it is.
opt<Entity> TryPlayer( const EditorProject& project, const DataDocument& graph )
{
    const auto graphIdMaybe = project.GetCatalog().TryIdOf( graph.GetPath() );
    const auto shownMaybe = project.GetWorkspace().TryShownScene();
    if ( not graphIdMaybe or not shownMaybe )
        return nullopt;
    const Scene& scene = shownMaybe->GetScene();
    for ( const Entity entity : scene.EntitiesWith<Animator>() )
        if ( const auto modelMaybe = scene.TryGet<Model>( entity );
             modelMaybe and scene.Get<Animator>( entity ).mGraph == *graphIdMaybe and
             project.GetCatalog().TryPathOf( modelMaybe->mAsset ) )
            return entity;
    return nullopt;
}
}

opt<AssetId> TryGraphModel( const EditorProject& project, const DataDocument& graph )
{
    if ( const auto entityMaybe = TryPlayer( project, graph ) )
        return project.GetWorkspace().TryShownScene()->GetScene().Get<Model>( *entityMaybe ).mAsset;
    const auto fittingMaybe = TryFitting( project, graph );
    return fittingMaybe ? project.GetCatalog().TryIdOf( *fittingMaybe ) : nullopt;
}

GraphPreview::GraphPreview( EditorProject& project, const DataDocument& document ) : mProject( project )
{
    // In the registry before the world loads it: the rest pose until the
    // document's graph reads.
    mGraph = mProject.GetAssets().Set<AnimationGraph>( mGraphId, AnimationGraph() );
    Scene scene;
    mSubject = CreateChild( scene, scene.Root(), *Text::TryFrom( "subject" ) );
    scene.Add<Transform>( mSubject );
    const Entity sun = CreateChild( scene, scene.Root(), *Text::TryFrom( "sun" ) );
    scene.Add<Transform>(
        sun, Transform{ .mPosition = vec3( 0.0f ), .mRotation = vec3( -0.7f, 0.6f, 0.0f ), .mScale = vec3( 1.0f ) } );
    scene.Add<DirectionalLight>( sun, DirectionalLight{ .mColor = Color(), .mIntensity = 3.0f, .mShadows = true } );
    // Every module: an animator steps only in a world that steps.
    mWorld = CreateScope<World>( project.GetApp(), std::move( scene ), WorldOptions{ .mEditing = false } );
    mCamera.mPitch = -0.2f;
    PickModel( document );
}

vector<AssetPath> GraphPreview::Models() const
{
    return ModelsWithClips( mProject );
}

OptRef<const AssetPath> GraphPreview::TryModel() const
{
    return mModelMaybe ? OptRef<const AssetPath>( *mModelMaybe ) : nullopt;
}

void GraphPreview::PickModel( const DataDocument& document )
{
    // As the scene shown has it: the model, and its materials with it.
    if ( const auto entityMaybe = TryPlayer( mProject, document ) )
    {
        const Model& model = mProject.GetWorkspace().TryShownScene()->GetScene().Get<Model>( *entityMaybe );
        mModelMaybe = *mProject.GetCatalog().TryPathOf( model.mAsset );
        Scene& own = mWorld->GetScene();
        own.Add<Model>( mSubject, model );
        own.Add<Animator>( mSubject, Animator{ .mGraph = mGraphId, .mSpeed = 1 } );
        return;
    }
    if ( const auto fittingMaybe = TryFitting( mProject, document ) )
        SetModel( *fittingMaybe );
}

void GraphPreview::SetModel( const AssetPath& path )
{
    const auto idMaybe = mProject.GetCatalog().TryIdOf( path );
    if ( not idMaybe )
        return;
    mModelMaybe = path;
    mFramed = false;
    Scene& scene = mWorld->GetScene();
    if ( scene.Has<Model>( mSubject ) )
        scene.Remove<Model>( mSubject );
    scene.Add<Model>( mSubject, Model{ .mAsset = *idMaybe, .mMaterials = {}, .mTint = Color() } );
    if ( not scene.Has<Animator>( mSubject ) )
        scene.Add<Animator>( mSubject, Animator{ .mGraph = mGraphId, .mSpeed = 1 } );
}

f32 GraphPreview::Parameter( const string& name ) const
{
    const auto found = mParameters.find( name );
    return found != mParameters.end() ? found->second : 0.0f;
}

void GraphPreview::SetParameter( const string& name, f32 value )
{
    mParameters[name] = value;
}

void GraphPreview::Trigger( const string& name )
{
    mTriggers.push_back( name );
}

opt<string> GraphPreview::TryState() const
{
    return const_cast<World&>( *mWorld ).Get<AnimationWorld>().TryState( mSubject );
}

opt<string> GraphPreview::TryLayerState( const string& layer ) const
{
    return const_cast<World&>( *mWorld ).Get<AnimationWorld>().TryLayerState( mSubject, layer ).value_or( nullopt );
}

opt<AnimationPlaying> GraphPreview::TryPlaying() const
{
    return const_cast<World&>( *mWorld ).Get<AnimationWorld>().TryPlaying( mSubject );
}

void GraphPreview::HoldClip( const string& clip, f32 phase )
{
    PlayClip( clip );
    mHeldMaybe = phase;
}

void GraphPreview::PlayClip( const string& clip )
{
    mHeldMaybe.reset();
    if ( mClip == clip )
        return;
    mClip = clip;
    // Named alike whatever clip it plays: held, the next one stands at the
    // same share.
    AnimationGraph alone;
    AnimationState state;
    state.mName = "clip";
    state.mClip = clip;
    alone.mStates.push_back( std::move( state ) );
    mGraph = mProject.GetAssets().Set<AnimationGraph>( mGraphId, std::move( alone ) );
}

void GraphPreview::PlayGraph()
{
    if ( mClip.empty() )
        return;
    mClip.clear();
    mHeldMaybe.reset();
    // Read from the document again.
    mShownVersion = ~u64( 0 );
}

void GraphPreview::Frame( const DataDocument& document, f64 elapsed )
{
    if ( document.Version() != mShownVersion and mClip.empty() )
    {
        mShownVersion = document.Version();
        auto graphMaybe = TryParseAnimationGraph( document.GetData().Write() );
        if ( graphMaybe )
        {
            mError.clear();
            // Parameters it starts with, as the graph has them, where none
            // was set here.
            for ( size_t at = 0; at < graphMaybe->mParameters.size(); ++at )
                mParameters.try_emplace( graphMaybe->mParameters[at].mName, graphMaybe->mParameters[at].mDefault );
            mGraph = mProject.GetAssets().Set<AnimationGraph>( mGraphId, std::move( *graphMaybe ) );
        }
        else
            mError = format( "{}:{}", document.GetPath().View(), graphMaybe.error() );
    }
    // The parameters as set here, before the steps the frame takes.
    AnimationWorld& animation = mWorld->Get<AnimationWorld>();
    if ( const auto graphMaybe = mGraph.TryGet() )
        for ( const AnimationParameter& parameter : graphMaybe->mParameters )
        {
            if ( parameter.mKind == AnimationParameterKind::Number )
                (void)animation.TrySet( mSubject, parameter.mName, Parameter( parameter.mName ) );
            else if ( parameter.mKind == AnimationParameterKind::Bool )
                (void)animation.TrySet( mSubject, parameter.mName, Parameter( parameter.mName ) != 0.0f );
        }
    for ( const string& trigger : mTriggers )
        (void)animation.TryTrigger( mSubject, trigger );
    mTriggers.clear();
    Scene& scene = mWorld->GetScene();
    if ( scene.Has<Animator>( mSubject ) )
        scene.Get<Animator>( mSubject ).mSpeed = mHeldMaybe ? 0.0f : 1.0f;
    if ( mHeldMaybe )
        animation.TrySeek( mSubject, *mHeldMaybe );
    mWorld->Frame( elapsed );

    // Framed on the model once it has come.
    if ( mFramed )
        return;
    for ( const RenderItem& item : mWorld->Get<RenderScene>().mItems )
        if ( const auto modelMaybe = item.mModel.TryGet() )
        {
            const auto [low, high] = BoundsOf( item.mWorld, modelMaybe->mMin, modelMaybe->mMax );
            mCamera.Frame( low, high );
            mFramed = true;
        }
}
}
