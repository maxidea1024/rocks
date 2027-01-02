#include <EditorBackend/WorldEditing/ActorRename.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <Core/Containers/Array.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <Object/PropertyPath.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/World.h>
#include <World/WorldSettings.generated.h>

namespace rocks::editor {

namespace {

CommandResult RenameRejected(const ActorRenameTarget& target, CommandIssue issue) noexcept {
    CommandResult result;
    result.status = CommandStatus::Rejected;
    result.issue = issue;
    result.revision = target.document != nullptr ? target.document->Revision() : 0;
    return result;
}

CommandResult RenameFailed(const ActorRenameTarget& target, ErrorCode error) noexcept {
    CommandResult result;
    result.status = CommandStatus::Failed;
    result.error = error;
    result.revision = target.document->Revision();
    return result;
}

CommandHeader RenameHeader(const ActorRenameTarget& target, uint64 revision,
                           uint64 transactionId = 0) noexcept {
    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = revision;
    header.transactionId = transactionId;
    return header;
}

} // namespace

StringView ActorRename::Trim(StringView text) noexcept {
    return text.TrimAscii();
}

ActorLabelIssue ActorRename::Validate(StringView text) noexcept {
    const StringView trimmed = Trim(text);
    if (trimmed.IsEmpty()) {
        return ActorLabelIssue::Empty;
    }

    return trimmed.ByteCount() > Actor::MaxLabelBytes ? ActorLabelIssue::TooLong
                                                      : ActorLabelIssue::None;
}

bool ActorRename::CanRename(World& world, ObjectHandle actor) noexcept {
    if (!world.HasActor(actor) || world.IsPendingDestroy(actor)) {
        return false;
    }

    return !world.With<LevelScript>(actor, [](LevelScript&) noexcept {}).IsOk() &&
           !world.With<WorldSettings>(actor, [](WorldSettings&) noexcept {}).IsOk();
}

CommandResult ActorRename::Rename(const ActorRenameTarget& target, uint64 revision,
                                  Span<const ObjectHandle> actors, StringView text) noexcept {
    if (!target.IsValid()) {
        return RenameRejected(target, CommandIssue::UnknownDocument);
    }

    if (Validate(text) != ActorLabelIssue::None) {
        return RenameRejected(target, CommandIssue::InvalidValue);
    }

    if (actors.IsEmpty()) {
        return RenameRejected(target, CommandIssue::NoTargets);
    }

    const StringView label = Trim(text);
    Array<ObjectHandle> changed(*target.allocator);
    for (const ObjectHandle actor : actors) {
        auto same = target.world->With<Actor>(
            actor, [label](Actor& value) noexcept { return value.Label() == label; });
        if (!same) {
            return RenameRejected(target, CommandIssue::StaleTarget);
        }

        if (!same.Value()) {
            if (auto added = changed.TryPushBack(actor); !added) {
                return RenameFailed(target, added.Error());
            }
        }
    }

    if (changed.IsEmpty()) {
        CommandResult unchanged;
        unchanged.revision = target.document->Revision();
        return unchanged;
    }

    PropertyPathBuffer path;
    if (!ParsePropertyPath(target.world->Objects(), target.world->Access(), changed[0],
                           Actor::LabelFieldName, path)) {
        return RenameRejected(target, CommandIssue::UnknownField);
    }

    FieldValue value(*target.allocator);
    value.kind = ValueKind::Utf8String;
    if (auto copied = value.string.TryAssign(label); !copied) {
        return RenameFailed(target, copied.Error());
    }

    const CommandResult begun = target.commands->BeginTransaction(
        RenameHeader(target, revision), changed.Size() == 1 ? OneTitle : ManyTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    return FinishCommandScope(
        *target.commands, target.document->Id(), begun.transactionId,
        target.commands->SetProperty(RenameHeader(target, begun.revision, begun.transactionId),
                                     changed.View(), path.View(), value),
        "rename an actor");
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
