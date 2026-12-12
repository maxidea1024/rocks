#include "OutlinerActions.h"

#include "../LevelEditorLog.h"

#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionTypes.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <World/Actor.generated.h>

namespace rocks::editor {

namespace {

CommandResult OutlinerRejected(const OutlinerEditTarget& target, CommandIssue issue) noexcept {
    CommandResult result;
    result.status = CommandStatus::Rejected;
    result.issue = issue;
    result.revision = target.document != nullptr ? target.document->Revision() : 0;
    return result;
}

CommandHeader OutlinerHeader(const OutlinerEditTarget& target, uint64 revision,
                             uint64 transactionId = 0) noexcept {
    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = revision;
    header.transactionId = transactionId;
    return header;
}

ObjectHandle OutlinerRootOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root ? root.Value() : ObjectHandle{};
}

// 범위를 닫는다(실패면 취소). 닫기가 실패하면 그 결과, 아니면 last에 닫은 revision을 싣는다.
CommandResult OutlinerFinishScope(const OutlinerEditTarget& target, uint64 transactionId,
                                  CommandResult last) noexcept {
    CommandHeader header = OutlinerHeader(target, AnyRevision, transactionId);
    if (!last.IsSuccess()) {
        const CommandResult cancelled = target.commands->CancelTransaction(header);
        if (!cancelled.IsSuccess()) {
            // 취소가 안 되면(진행 중 끌기·적용 중 — Busy) 앞 대상의 바뀜은 남는다. 범위가 열린
            // 채 남으면 뒤 명령이 모두 그 안에 들어가므로 닫는다(UE도 Transaction 안 바뀜은 되돌릴
            // 수 없으면 기록으로 남는다).
            Log::Error(LogLevelEditor,
                       "The Outliner could not cancel a failed edit ({Status}, {Issue}); the "
                       "changes made so far are kept",
                       CommandStatusName(cancelled.status), CommandIssueName(cancelled.issue));
            const CommandResult ended = target.commands->EndTransaction(header);
            if (!ended.IsSuccess()) {
                Log::Error(LogLevelEditor,
                           "The Outliner could not close the failed edit either ({Status}, "
                           "{Issue})",
                           CommandStatusName(ended.status), CommandIssueName(ended.issue));
            }
        }

        return last;
    }

    CommandResult ended = target.commands->EndTransaction(header);
    if (!ended.IsSuccess()) {
        return ended;
    }

    last.revision = ended.revision;
    return last;
}

} // namespace

StringView OutlinerActions::TrimLabel(StringView text) noexcept {
    return text.TrimAscii();
}

OutlinerLabelIssue OutlinerActions::ValidateLabel(StringView text) noexcept {
    const StringView trimmed = TrimLabel(text);
    if (trimmed.IsEmpty()) {
        return OutlinerLabelIssue::Empty;
    }

    return trimmed.ByteCount() > Actor::MaxLabelBytes ? OutlinerLabelIssue::TooLong
                                                      : OutlinerLabelIssue::None;
}

CommandResult OutlinerActions::Rename(const OutlinerEditTarget& target, uint64 revision,
                                      ObjectHandle actor, StringView text) noexcept {
    if (!target.IsValid()) {
        return OutlinerRejected(target, CommandIssue::UnknownDocument);
    }

    if (ValidateLabel(text) != OutlinerLabelIssue::None) {
        return OutlinerRejected(target, CommandIssue::InvalidValue);
    }

    const StringView label = TrimLabel(text);
    auto same = target.world->With<Actor>(
        actor, [label](Actor& value) noexcept { return value.Label() == label; });
    if (!same) {
        return OutlinerRejected(target, CommandIssue::StaleTarget);
    }

    if (same.Value()) {
        CommandResult unchanged;
        unchanged.revision = target.document->Revision();
        return unchanged;
    }

    PropertyPathBuffer path;
    if (!ParsePropertyPath(target.world->Objects(), target.world->Access(), actor,
                           Actor::LabelFieldName, path)) {
        return OutlinerRejected(target, CommandIssue::UnknownField);
    }

    FieldValue value(*target.allocator);
    value.kind = ValueKind::Utf8String;
    if (!value.string.TryAssign(label)) {
        CommandResult failed;
        failed.status = CommandStatus::Failed;
        failed.error = ErrorCode::OutOfMemory;
        failed.revision = target.document->Revision();
        return failed;
    }

    const CommandResult begun =
        target.commands->BeginTransaction(OutlinerHeader(target, revision), RenameTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    const ObjectHandle targets[] = {actor};
    const CommandResult set = target.commands->SetProperty(
        OutlinerHeader(target, begun.revision, begun.transactionId), targets, path.View(), value);
    return OutlinerFinishScope(target, begun.transactionId, set);
}

CommandResult OutlinerActions::Delete(const OutlinerEditTarget& target, uint64 revision,
                                      Span<const ObjectHandle> actors) noexcept {
    if (!target.IsValid()) {
        return OutlinerRejected(target, CommandIssue::UnknownDocument);
    }

    if (actors.IsEmpty()) {
        return OutlinerRejected(target, CommandIssue::NoTargets);
    }

    return target.structure->DestroyObjects(OutlinerHeader(target, revision), actors);
}

CommandResult OutlinerActions::Select(const OutlinerEditTarget& target,
                                      Span<const ObjectHandle> actors) noexcept {
    if (!target.IsValid()) {
        return OutlinerRejected(target, CommandIssue::UnknownDocument);
    }

    return target.commands->Select(
        OutlinerHeader(target, AnyRevision),
        SelectionEdit{.mode = SelectionMode::Replace, .handles = actors});
}

ActorAttachCheck OutlinerActions::CheckAttach(World& world, Span<const ObjectHandle> dragged,
                                              ObjectHandle target) noexcept {
    if (dragged.IsEmpty()) {
        return ActorAttachCheck::NotActor;
    }

    for (const ObjectHandle child : dragged) {
        if (const ActorAttachCheck check = CheckAttachActor(world, child, target);
            check != ActorAttachCheck::Allowed) {
            return check;
        }
    }

    return ActorAttachCheck::Allowed;
}

ActorAttachCheck OutlinerActions::CheckDetach(World& world,
                                              Span<const ObjectHandle> dragged) noexcept {
    for (const ObjectHandle child : dragged) {
        if (CheckDetachActor(world, child) == ActorAttachCheck::Allowed) {
            return ActorAttachCheck::Allowed;
        }
    }

    return ActorAttachCheck::NotAttached;
}

CommandResult OutlinerActions::Attach(const OutlinerEditTarget& target, uint64 revision,
                                      Span<const ObjectHandle> dragged,
                                      ObjectHandle parent) noexcept {
    if (!target.IsValid()) {
        return OutlinerRejected(target, CommandIssue::UnknownDocument);
    }

    if (CheckAttach(*target.world, dragged, parent) != ActorAttachCheck::Allowed) {
        return OutlinerRejected(target, CommandIssue::InvalidTarget);
    }

    const ObjectHandle parentRoot = OutlinerRootOf(*target.world, parent);
    const CommandResult begun =
        target.commands->BeginTransaction(OutlinerHeader(target, revision), AttachTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    CommandResult last = begun;
    for (const ObjectHandle child : dragged) {
        last = target.structure->Attach(OutlinerHeader(target, last.revision, begun.transactionId),
                                        OutlinerRootOf(*target.world, child), parentRoot);
        if (!last.IsSuccess()) {
            break;
        }
    }

    return OutlinerFinishScope(target, begun.transactionId, last);
}

CommandResult OutlinerActions::Detach(const OutlinerEditTarget& target, uint64 revision,
                                      Span<const ObjectHandle> dragged) noexcept {
    if (!target.IsValid()) {
        return OutlinerRejected(target, CommandIssue::UnknownDocument);
    }

    if (CheckDetach(*target.world, dragged) != ActorAttachCheck::Allowed) {
        return OutlinerRejected(target, CommandIssue::InvalidTarget);
    }

    const CommandResult begun =
        target.commands->BeginTransaction(OutlinerHeader(target, revision), DetachTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    CommandResult last = begun;
    for (const ObjectHandle child : dragged) {
        if (CheckDetachActor(*target.world, child) != ActorAttachCheck::Allowed) {
            continue;
        }

        last = target.structure->Detach(OutlinerHeader(target, last.revision, begun.transactionId),
                                        OutlinerRootOf(*target.world, child));
        if (!last.IsSuccess()) {
            break;
        }
    }

    return OutlinerFinishScope(target, begun.transactionId, last);
}

} // namespace rocks::editor
