#include "LevelScriptFieldTask.h"

#include "LevelScriptFields.h"
#include "LevelScriptSources.h"

#include <Core/Error.h>
#include <Core/Move.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/WorldEditing/EditorLevelSession.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Localization/Loc.h>
#include <Object/ObjectRegistry.h>
#include <Object/PropertyPath.h>
#include <World/World.h>

namespace rocks::editor {

namespace level_script_field_task_file {

namespace {

constexpr StringView CommandTitle = "Add Reference to Level Script";

constexpr TextLiteral WaitingLiteral = Loc("LevelEditor.LevelScript.Field.Waiting",
                                           "Waiting for the level script field {Field} to compile");
constexpr TextLiteral DoneLiteral =
    Loc("LevelEditor.LevelScript.Field.Done", "The level script field {Field} is set to {Actor}");
constexpr TextLiteral FailedLiteral =
    Loc("LevelEditor.LevelScript.Field.Failed", "Could not set the level script field {Field}");
constexpr TextLiteral ActorGoneText =
    Loc("LevelEditor.LevelScript.Field.ActorGone", "The actor {Actor} is no longer in the level.");
constexpr TextLiteral RejectedText =
    Loc("LevelEditor.LevelScript.Field.Rejected", "The field does not accept {Actor} ({Error}).");

constexpr TextLiteral NotEditableText =
    Loc("LevelEditor.LevelScript.Field.NotEditable",
        "The compiled field {Field} is not an ''@edit'' reference, so the editor can't set it.");
constexpr TextLiteral UnreadableText =
    Loc("LevelEditor.LevelScript.Field.Unreadable", "The field could not be read ({Error}).");

} // namespace

} // namespace level_script_field_task_file

using namespace level_script_field_task_file;

LevelScriptFieldTask::LevelScriptFieldTask(Allocator& allocator) noexcept
    : allocator_(allocator), actor_(allocator), className_(allocator), field_(allocator),
      actorName_(allocator) {
}

Result<void> LevelScriptFieldTask::Initialize(const Args& args) noexcept {
    auto actor = args.world.MakeEntityRef(allocator_, args.actor, args.level);
    if (!actor) {
        return Result<void>::Failure(actor.Error());
    }

    Result<void> kept = className_.TryAssign(args.className);
    if (kept) {
        kept = field_.TryAssign(args.field);
    }

    if (kept) {
        kept = actorName_.TryAssign(args.actorName);
    }

    if (kept) {
        actor_ = Move(actor.Value());
    }

    return kept;
}

bool LevelScriptFieldTask::IsFor(World& world, ObjectHandle level,
                                 ObjectHandle actor) const noexcept {
    return !actor.IsNull() && world.Resolve(actor_, level) == actor;
}

Text LevelScriptFieldTask::WaitingText() const noexcept {
    return Text::Format(WaitingLiteral, {{"Field", Text::FromValue(field_.View())}});
}

Text LevelScriptFieldTask::DoneText() const noexcept {
    return Text::Format(DoneLiteral, {{"Field", Text::FromValue(field_.View())},
                                      {"Actor", Text::FromValue(actorName_.View())}});
}

Text LevelScriptFieldTask::FailedText() const noexcept {
    return Text::Format(FailedLiteral, {{"Field", Text::FromValue(field_.View())}});
}

bool LevelScriptFieldTask::IsObsolete(EditorLevelSession& levels) const noexcept {
    World& world = *levels.GetWorld();
    const ObjectHandle script = world.GetLevelScript(levels.Level());
    if (script.IsNull()) {
        return true;
    }

    auto lease = world.Objects().AcquireType(world.Access(), script);
    return lease && LevelScriptTypeName(lease.Value().Schema()) != className_.View();
}

LevelScriptWaitResult LevelScriptFieldTask::Try(EditorLevelSession& levels,
                                                Text& problem) noexcept {
    World& world = *levels.GetWorld();
    const ObjectHandle script = world.GetLevelScript(levels.Level());
    Guid id{};
    ValueKind kind = ValueKind::Opaque;
    {
        // 값을 쓰는 동안 타입을 쥐지 않는다.
        auto lease = world.Objects().AcquireType(world.Access(), script);
        bool exists = false;
        const FieldSchema* field =
            lease ? FindLevelScriptField(lease.Value().Schema(), field_.View(), &exists) : nullptr;
        if (field == nullptr && exists) {
            // 사용자가 넣은 필드를 고쳤다. 기다려도 지정할 수 없다.
            problem = Text::Format(NotEditableText, {{"Field", Text::FromValue(field_.View())}});
            return LevelScriptWaitResult::Failed;
        }

        if (field == nullptr) {
            return LevelScriptWaitResult::Pending;
        }

        id = field->id;
        kind = field->value.kind;
    }

    const ObjectHandle actor = world.Resolve(actor_, levels.Level());
    if (actor.IsNull()) {
        problem = Text::Format(ActorGoneText, {{"Actor", Text::FromValue(actorName_.View())}});
        return LevelScriptWaitResult::Failed;
    }

    auto current = ReadLevelScriptField(world, script, id, allocator_);
    if (!current) {
        // 읽지 못한 값을 덮어쓰지 않는다.
        problem = Text::Format(UnreadableText,
                               {{"Error", Text::FromValue(ErrorCodeName(current.Error()))}});
        return LevelScriptWaitResult::Failed;
    }

    if (!current.Value().IsNull()) {
        return current.Value() == actor ? LevelScriptWaitResult::Done
                                        : LevelScriptWaitResult::Obsolete;
    }

    const PathStep steps[] = {{id}};
    const ObjectHandle targets[] = {script};
    FieldValue value(allocator_);
    value.kind = kind;
    value.reference = actor;
    CommandHeader header;
    header.document = levels.Document()->Id();
    const CommandResult set = levels.Commands().SetProperty(
        header, targets, PropertyPath{.steps = steps}, value, nullptr, CommandTitle);
    if (set.IsSuccess()) {
        return LevelScriptWaitResult::Done;
    }

    if (set.issue == CommandIssue::Busy) {
        return LevelScriptWaitResult::Busy;
    }

    const StringView reason = set.status == CommandStatus::Rejected ? CommandIssueName(set.issue)
                                                                    : ErrorCodeName(set.error);
    problem = Text::Format(RejectedText, {{"Actor", Text::FromValue(actorName_.View())},
                                          {"Error", Text::FromValue(reason)}});
    return LevelScriptWaitResult::Failed;
}

} // namespace rocks::editor
