#include "AnimationBlendPreviewMessage.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace animation_blend_preview_message {

constexpr TextLiteral NoSkeletonText =
    Loc("AnimationBlendEditor.Preview.NoSkeleton", "The skeleton of this blend is missing");
constexpr TextLiteral NoMeshText =
    Loc("AnimationBlendEditor.Preview.NoMesh", "No skeletal mesh uses this skeleton");
constexpr TextLiteral MeshFailedText = Loc("AnimationBlendEditor.Preview.MeshFailed",
                                           "The preview mesh could not be loaded; see the log");
constexpr TextLiteral LastValidText =
    Loc("AnimationBlendEditor.Preview.LastValid", "Preview is showing the last valid blend");
constexpr TextLiteral EmptyText =
    Loc("AnimationBlendEditor.Preview.Empty", "Place a sample to see the preview");
constexpr TextLiteral HasIssuesText = Loc("AnimationBlendEditor.Preview.HasIssues",
                                          "The blend has problems. Fix them to see the preview");
constexpr TextLiteral NotSavedText =
    Loc("AnimationBlendEditor.Preview.NotSaved", "Save the blend to see the preview");
constexpr TextLiteral MissingAssetText = Loc("AnimationBlendEditor.Preview.MissingAsset",
                                             "The blend uses an asset that no longer exists");
constexpr TextLiteral UpdateFailedText = Loc("AnimationBlendEditor.Preview.UpdateFailed",
                                             "The preview could not be updated; see the log");
constexpr TextLiteral PlayFailedText =
    Loc("AnimationBlendEditor.Preview.PlayFailed", "The blend could not be played; see the log");
constexpr TextLiteral BaseFailedText =
    Loc("AnimationBlendEditor.Preview.BaseFailed",
        "The preview base clip could not be used; the reference pose is shown instead");

} // namespace animation_blend_preview_message

AnimationBlendPreviewMessage
ChooseAnimationBlendPreviewMessage(const AnimationBlendPreviewStatus& status) noexcept {
    using Message = AnimationBlendPreviewMessage;
    if (status.mesh == AnimationPreviewMeshChoice::NoSkeleton) {
        return Message::NoSkeleton;
    }

    if (status.mesh == AnimationPreviewMeshChoice::NoMesh) {
        return Message::NoMesh;
    }

    if (status.isMeshFailed) {
        return Message::MeshFailed;
    }

    if (status.blend != AnimationBlendState::Ready) {
        if (status.isShown) {
            return Message::LastValid;
        }

        return status.blend == AnimationBlendState::Empty ? Message::Empty : Message::HasIssues;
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

    if (status.isPlayFailed) {
        return Message::PlayFailed;
    }

    return status.isBaseFailed ? Message::BaseFailed : Message::None;
}

Text AnimationBlendPreviewMessageText(AnimationBlendPreviewMessage message) noexcept {
    using namespace animation_blend_preview_message;
    using Message = AnimationBlendPreviewMessage;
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
    case Message::BaseFailed:
        return Text(BaseFailedText);
    }

    return Text();
}

} // namespace rocks::editor
