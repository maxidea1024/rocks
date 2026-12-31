#include "AnimationGraphPreviewMessage.h"

#include <Localization/Loc.h>

#include <Base/InitializerList.h>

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
constexpr TextLiteral OuterUnreadableText =
    Loc("AnimationGraphEditor.Preview.OuterUnreadable",
        "{Outer} could not be read; previewing this graph alone");
constexpr TextLiteral OuterErrorsText = Loc("AnimationGraphEditor.Preview.OuterErrors",
                                            "{Outer} has errors; previewing this graph alone");
constexpr TextLiteral NoOuterLayerText =
    Loc("AnimationGraphEditor.Preview.NoOuterLayer",
        "{Outer} has no layer named {Layer}; previewing this graph alone");
constexpr TextLiteral NoOuterLayerChosenText =
    Loc("AnimationGraphEditor.Preview.NoOuterLayerChosen",
        "No layer of {Outer} is chosen; previewing this graph alone");
constexpr TextLiteral OuterRecursiveText =
    Loc("AnimationGraphEditor.Preview.OuterRecursive",
        "{Outer} uses this graph around the layer {Layer}; previewing this graph alone");
constexpr TextLiteral OuterRejectedText =
    Loc("AnimationGraphEditor.Preview.OuterRejected",
        "{Outer} cannot play this graph in the layer {Layer}: {Reason}",
        {.note = "Reason is a sentence without a period."});
constexpr TextLiteral NotPostProcessText =
    Loc("AnimationGraphEditor.Preview.NotPostProcess",
        "This graph needs exactly one input pose to run as the post-process graph of the mesh");
constexpr TextLiteral PlayFailedText =
    Loc("AnimationGraphEditor.Preview.PlayFailed", "The graph could not be played; see the log");

// 바깥 그래프 안에서 재생하지 못하는 까닭이다. 할 수 있거나 고르지 않았으면 None이다.
Message OuterMessage(const AnimationGraphPreviewStatus& status) noexcept {
    switch (status.outer) {
    case AnimationGraphOuterState::Alone:
        break;
    case AnimationGraphOuterState::Ready:
        return status.isOuterRejected ? Message::OuterRejected : Message::None;
    case AnimationGraphOuterState::Unreadable:
        return Message::OuterUnreadable;
    case AnimationGraphOuterState::NoProgram:
        return Message::OuterErrors;
    case AnimationGraphOuterState::NoLayer:
        return Message::NoOuterLayer;
    case AnimationGraphOuterState::Recursive:
        return Message::OuterRecursive;
    }

    return Message::None;
}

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

    if (const Message outer = animation_graph_preview_message::OuterMessage(status);
        outer != Message::None) {
        return outer;
    }

    if (status.hasWrongInputs) {
        return Message::NotPostProcess;
    }

    return status.isPlayFailed ? Message::PlayFailed : Message::None;
}

Text AnimationGraphPreviewMessageText(AnimationGraphPreviewMessage message,
                                      const AnimationGraphOuterNames& names) noexcept {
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
    case Message::OuterUnreadable:
        return OuterUnreadableText.Format({{"Outer", names.graph}});
    case Message::OuterErrors:
        return OuterErrorsText.Format({{"Outer", names.graph}});
    case Message::NoOuterLayer:
        return names.layer.IsEmpty()
                   ? NoOuterLayerChosenText.Format({{"Outer", names.graph}})
                   : NoOuterLayerText.Format({{"Outer", names.graph}, {"Layer", names.layer}});
    case Message::OuterRecursive:
        return OuterRecursiveText.Format({{"Outer", names.graph}, {"Layer", names.layer}});
    case Message::OuterRejected:
        return OuterRejectedText.Format(
            {{"Outer", names.graph}, {"Layer", names.layer}, {"Reason", names.reason}});
    case Message::NotPostProcess:
        return Text(NotPostProcessText);
    case Message::PlayFailed:
        return Text(PlayFailedText);
    }

    return Text();
}

} // namespace rocks::editor
