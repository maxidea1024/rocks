#include "AnimationCompositionPreviewMessage.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_composition_preview_message {

constexpr TextLiteral NoSkeletonText = Loc("AnimationCompositionEditor.Preview.NoSkeleton",
                                           "The skeleton of this composition is missing");
constexpr TextLiteral NoMeshText =
    Loc("AnimationCompositionEditor.Preview.NoMesh", "No skeletal mesh uses this skeleton");
constexpr TextLiteral MeshFailedText = Loc("AnimationCompositionEditor.Preview.MeshFailed",
                                           "The preview mesh could not be loaded; see the log");
constexpr TextLiteral LastValidText = Loc("AnimationCompositionEditor.Preview.LastValid",
                                          "Preview is showing the last valid composition");
constexpr TextLiteral EmptyText =
    Loc("AnimationCompositionEditor.Preview.Empty", "Add an animation to see the preview");
constexpr TextLiteral HasIssuesText =
    Loc("AnimationCompositionEditor.Preview.HasIssues",
        "The composition has problems. Fix them to see the preview");
constexpr TextLiteral NotSavedText =
    Loc("AnimationCompositionEditor.Preview.NotSaved", "Save the composition to see the preview");
constexpr TextLiteral MissingAssetText = Loc("AnimationCompositionEditor.Preview.MissingAsset",
                                             "The composition uses an asset that no longer exists");
constexpr TextLiteral UpdateFailedText = Loc("AnimationCompositionEditor.Preview.UpdateFailed",
                                             "The preview could not be updated; see the log");
constexpr TextLiteral PlayFailedText = Loc("AnimationCompositionEditor.Preview.PlayFailed",
                                           "The composition could not be played; see the log");

} // namespace animation_composition_preview_message

AnimationCompositionPreviewMessage
ChooseAnimationCompositionPreviewMessage(const AnimationCompositionPreviewStatus& status) noexcept {
    using Message = AnimationCompositionPreviewMessage;
    if (status.mesh == AnimationPreviewMeshChoice::NoSkeleton) {
        return Message::NoSkeleton;
    }

    if (status.mesh == AnimationPreviewMeshChoice::NoMesh) {
        return Message::NoMesh;
    }

    if (status.isMeshFailed) {
        return Message::MeshFailed;
    }

    if (status.composition == AnimationCompositionState::Empty ||
        status.composition == AnimationCompositionState::HasIssues) {
        if (status.isShown) {
            return Message::LastValid;
        }

        return status.composition == AnimationCompositionState::Empty ? Message::Empty
                                                                      : Message::HasIssues;
    }

    if (status.unshown == UnshownEditsReason::NoFile) {
        return Message::NotSaved;
    }

    if (status.unshown == UnshownEditsReason::MissingReference) {
        return Message::MissingAsset;
    }

    if (status.isUpdateFailed) {
        return Message::UpdateFailed;
    }

    return status.isPlayFailed ? Message::PlayFailed : Message::None;
}

Text AnimationCompositionPreviewMessageText(AnimationCompositionPreviewMessage message) noexcept {
    using namespace animation_composition_preview_message;
    using Message = AnimationCompositionPreviewMessage;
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
    case Message::Empty:
        return Text(EmptyText);
    case Message::HasIssues:
        return Text(HasIssuesText);
    case Message::NotSaved:
        return Text(NotSavedText);
    case Message::MissingAsset:
        return Text(MissingAssetText);
    case Message::UpdateFailed:
        return Text(UpdateFailedText);
    case Message::PlayFailed:
        return Text(PlayFailedText);
    }

    return Text();
}

} // namespace rocks::editor
