#include "IkRigPreviewMessage.h"

#include <Localization/Loc.h>

namespace rocks::editor {

namespace ik_rig_preview_message {

constexpr TextLiteral NoMeshText =
    Loc("IkRigEditor.Preview.NoMesh", "Set a preview mesh in the asset settings to see the rig");
constexpr TextLiteral MeshFailedText =
    Loc("IkRigEditor.Preview.MeshFailed", "The preview mesh could not be loaded; see the log");
constexpr TextLiteral NoSolversText =
    Loc("IkRigEditor.Preview.NoSolvers", "The rig has no solvers, so goals do not move the mesh");
constexpr TextLiteral NoRunningSolverText =
    Loc("IkRigEditor.Preview.NoRunningSolver",
        "No solver can run on this mesh; see the IK Rig Output Log");
constexpr TextLiteral PlayFailedText = Loc(
    "IkRigEditor.Preview.PlayFailed", "The animation cannot be played on this mesh; see the log");

} // namespace ik_rig_preview_message

IkRigPreviewMessage ChooseIkRigPreviewMessage(const IkRigPreviewStatus& status) noexcept {
    using Message = IkRigPreviewMessage;
    if (status.mesh == AnimationPreviewMeshChoice::NoMesh ||
        status.mesh == AnimationPreviewMeshChoice::NoSkeleton) {
        return Message::NoMesh;
    }

    if (status.isMeshFailed) {
        return Message::MeshFailed;
    }

    if (!status.hasSolvers) {
        return Message::NoSolvers;
    }

    if (status.isBound && !status.hasRunningSolver) {
        return Message::NoRunningSolver;
    }

    return status.isPlayFailed ? Message::PlayFailed : Message::None;
}

IkRigPreviewHealth FindIkRigPreviewHealth(const IkRigPreviewStatus& status) noexcept {
    switch (ChooseIkRigPreviewMessage(status)) {
    case IkRigPreviewMessage::NoMesh:
    case IkRigPreviewMessage::MeshFailed:
    case IkRigPreviewMessage::NoSolvers:
    case IkRigPreviewMessage::NoRunningSolver:
        return IkRigPreviewHealth::CannotSolve;
    case IkRigPreviewMessage::None:
    case IkRigPreviewMessage::PlayFailed:
        break;
    }

    return status.hasIssues ? IkRigPreviewHealth::HasIssues : IkRigPreviewHealth::Ready;
}

Text IkRigPreviewMessageText(IkRigPreviewMessage message) noexcept {
    using namespace ik_rig_preview_message;
    switch (message) {
    case IkRigPreviewMessage::None:
        break;
    case IkRigPreviewMessage::NoMesh:
        return Text(NoMeshText);
    case IkRigPreviewMessage::MeshFailed:
        return Text(MeshFailedText);
    case IkRigPreviewMessage::NoSolvers:
        return Text(NoSolversText);
    case IkRigPreviewMessage::NoRunningSolver:
        return Text(NoRunningSolverText);
    case IkRigPreviewMessage::PlayFailed:
        return Text(PlayFailedText);
    }

    return Text();
}

} // namespace rocks::editor
