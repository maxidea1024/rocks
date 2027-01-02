#include <EditorBackend/Commands/CommandTypes.h>

namespace rocks::editor {

StringView CommandStatusName(CommandStatus status) noexcept {
    switch (status) {
    case CommandStatus::Success:
        return "Success";
    case CommandStatus::Conflict:
        return "Conflict";
    case CommandStatus::Rejected:
        return "Rejected";
    case CommandStatus::Failed:
        return "Failed";
    }

    return "Unknown";
}

StringView CommandIssueName(CommandIssue issue) noexcept {
    switch (issue) {
    case CommandIssue::None:
        return "None";
    case CommandIssue::UnknownDocument:
        return "UnknownDocument";
    case CommandIssue::WrongThread:
        return "WrongThread";
    case CommandIssue::Busy:
        return "Busy";
    case CommandIssue::ReadOnly:
        return "ReadOnly";
    case CommandIssue::NotPermitted:
        return "NotPermitted";
    case CommandIssue::TransactionMismatch:
        return "TransactionMismatch";
    case CommandIssue::ShuttingDown:
        return "ShuttingDown";
    case CommandIssue::NoHistory:
        return "NoHistory";
    case CommandIssue::UndoBarrier:
        return "UndoBarrier";
    case CommandIssue::NoTargets:
        return "NoTargets";
    case CommandIssue::StaleTarget:
        return "StaleTarget";
    case CommandIssue::NotInDocument:
        return "NotInDocument";
    case CommandIssue::InvalidTarget:
        return "InvalidTarget";
    case CommandIssue::UnsupportedDocument:
        return "UnsupportedDocument";
    case CommandIssue::UnknownField:
        return "UnknownField";
    case CommandIssue::NotEditable:
        return "NotEditable";
    case CommandIssue::WrongScope:
        return "WrongScope";
    case CommandIssue::Disabled:
        return "Disabled";
    case CommandIssue::TypeMismatch:
        return "TypeMismatch";
    case CommandIssue::InvalidValue:
        return "InvalidValue";
    case CommandIssue::DocumentRule:
        return "DocumentRule";
    case CommandIssue::PlacedPrefab:
        return "PlacedPrefab";
    case CommandIssue::PlacedPrefabTransform:
        return "PlacedPrefabTransform";
    case CommandIssue::PlacedPrefabIdentity:
        return "PlacedPrefabIdentity";
    case CommandIssue::PlacedPrefabReference:
        return "PlacedPrefabReference";
    case CommandIssue::PlacedPrefabEvent:
        return "PlacedPrefabEvent";
    case CommandIssue::PlacedPrefabAttachment:
        return "PlacedPrefabAttachment";
    case CommandIssue::PlacedPrefabRoot:
        return "PlacedPrefabRoot";
    case CommandIssue::ChildActor:
        return "ChildActor";
    }

    return "Unknown";
}

} // namespace rocks::editor
