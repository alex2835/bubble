#pragma once
#include "bubble/scene/entity.hpp"
#include "bubble/types/containers.hpp"
#include "bubble/world/transform.hpp"

namespace bubble
{
// What the last step moved: where it was before it and after.
struct StepMoves
{
    struct MovedTransform
    {
        Entity mEntity;
        Transform mBefore;
        Transform mAfter;
    };
    struct MovedOffset
    {
        Entity mEntity;
        mat4 mBefore{ 1.0f };
        mat4 mAfter{ 1.0f };
    };

    vector<MovedTransform> mTransforms;
    vector<MovedOffset> mOffsets;
};

// Frames come at any rate and steps at their own: between two steps the
// frame's phases find what the last one moved on its way - in Transform
// itself, so a camera's script follows what is drawn -, and the scene has
// the steps' own positions back once the frame is over: a step, a snapshot,
// the editor see nothing of it. What the frame's code wrote stays written.
class StepBlend
{
public:
    // The step the frame is shown by begins, and is done.
    void Before( const Scene& scene );
    void After( const Scene& scene );
    // The step put it where it is.
    void Put( Entity entity );
    // Nothing moved: what is there is shown as it is.
    void Clear();

    // From here to Hide the scene is `alpha` of the way through the step.
    void Show( Scene& scene, f32 alpha );
    void Hide( Scene& scene );
    bool Showing() const { return mShowing; }

    const StepMoves& Moves() const { return mMoves; }
    void SetMoves( StepMoves moves ) { mMoves = std::move( moves ); }

private:
    struct Was
    {
        Entity mEntity;
        Entity mParent;
        Transform mTransform;
    };
    struct ShownTransform
    {
        Entity mEntity;
        Transform mShown;
        Transform mTrue;
    };
    struct ShownOffset
    {
        Entity mEntity;
        mat4 mShown{ 1.0f };
        mat4 mTrue{ 1.0f };
    };

    StepMoves mMoves;
    bool mShowing = false;
    // Kept between frames for their room.
    vector<Was> mWas;
    vector<Entity> mPut;
    vector<pair<Entity, mat4>> mOffsetsWere;
    vector<ShownTransform> mShownTransforms;
    vector<ShownOffset> mShownOffsets;
};
}
