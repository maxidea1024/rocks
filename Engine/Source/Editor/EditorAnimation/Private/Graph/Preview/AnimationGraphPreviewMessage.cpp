#include "AnimationGraphPreviewMessage.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_graph_preview_message {

using Message = AnimationGraphPreviewMessage;

constexpr TextLiteral NoSkeletonText =
    Loc("AnimationGraphEditor.Preview.NoSkeleton", "Choose a skeleton in the Details panel");
constexpr TextLiteral NoMeshText =
    Loc("AnimationGraphEditor.Preview.NoMesh", "No skeletal mesh uses this skeleton");
constexpr TextLiteral MeshFailedText = Loc("AnimationGraphEditor.Preview.MeshFailed",
                                           "The preview mesh could not be loaded; see the log");
constexpr TextLiteral LastValidText =
    Loc("AnimationGraphEditor.Preview.LastValid", "Preview is showing the last valid graph");
constexpr TextLiteral GraphErrorsText = Loc("AnimationGraphEditor.Preview.GraphErrors",
                                            "The graph has errors. Fix them to see the preview");
constexpr TextLiteral NotSavedText =
    Loc("AnimationGraphEditor.Preview.NotSaved", "Save the graph to see the preview");
constexpr TextLiteral MissingAssetText = Loc("AnimationGraphEditor.Preview.MissingAsset",
                                             "The graph uses an asset that no longer exists");
constexpr TextLiteral NotPostProcessText =
    Loc("AnimationGraphEditor.Preview.NotPostProcess",
        "This graph needs exactly one input pose to run as the post-process graph of the mesh");
constexpr TextLiteral PlayFailedText =
    Loc("AnimationGraphEditor.Preview.PlayFailed", "The graph could not be played; see the log");

} // namespace animation_graph_preview_message

AnimationGraphPreviewMessage
ChooseAnimationGraphPreviewMessage(const AnimationGraphPreviewStatus& status) noexcept {
    using Message = AnimationGraphPreviewMessage;
    if (status.mesh == AnimationPreviewMeshChoice::NoSkeleton) {
        return Message::NoSkeleton;
    }

    if (status.mesh == AnimationPreviewMeshChoice::NoMesh) {
        return Message::NoMesh;
    }

    if (status.isMeshFailed) {
        return Message::MeshFailed;
    }

    if (status.hasErrors) {
        return status.isPlaying ? Message::LastValid : Message::GraphErrors;
    }

    if (status.unshown == UnshownEditsReason::NoFile) {
        return Message::NotSaved;
    }

    if (status.unshown == UnshownEditsReason::MissingReference) {
        return Message::MissingAsset;
    }

    if (status.hasWrongInputs) {
        return Message::NotPostProcess;
    }

    return status.isPlayFailed ? Message::PlayFailed : Message::None;
}

Text AnimationGraphPreviewMessageText(AnimationGraphPreviewMessage message) noexcept {
    using namespace animation_graph_preview_message;
    switch (message) {
    case Message::None:
        break;
    case Message::NoSkeleton:
        return Text(NoSkeletonText);
    case Message::NoMesh:
        return Text(NoMeshText);
    case Message::MeshFailed:
        return Text(MeshFailedText);
    case Message::LastValid:
        return Text(LastValidText);
    case Message::GraphErrors:
        return Text(GraphErrorsText);
    case Message::NotSaved:
        return Text(NotSavedText);
    case Message::MissingAsset:
        return Text(MissingAssetText);
    case Message::NotPostProcess:
        return Text(NotPostProcessText);
    case Message::PlayFailed:
        return Text(PlayFailedText);
    }

    return Text();
}

} // namespace rocks::editor
