#include "OutlinerActions.h"

#include "../LevelEditorLog.h"
#include "../Placement/PlacementInitialScale.h"

#include <Core/Containers/Array.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/Selection/SelectionTypes.h>
#include <EditorBackend/WorldEditing/ActorFolders.h>
#include <EditorBackend/WorldEditing/ActorLabels.h>
#include <EditorBackend/WorldEditing/ActorListing.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <Localization/TextSort.h>
#include <Object/PropertyPath.h>
#include <Object/RuntimeTypeOps.h>
#include <Object/TypeLease.h>
#include <World/Actor.generated.h>
#include <World/LevelScript.generated.h>
#include <World/LevelScript.h>
#include <World/SceneComponent.generated.h>

namespace rocks::editor {

namespace {

CommandResult OutlinerRejected(const OutlinerEditTarget& target, CommandIssue issue) noexcept {
    CommandResult result;
    result.status = CommandStatus::Rejected;
    result.issue = issue;
    result.revision = target.document != nullptr ? target.document->Revision() : 0;
    return result;
}

// 붙이기·떼기 판정의 거부다. prefab 인스턴스의 것이면 문서에 알려 까닭을 화면에 보인다.
CommandResult OutlinerAttachRejected(const OutlinerEditTarget& target,
                                     ActorAttachCheck check) noexcept {
    if (check != ActorAttachCheck::PlacedPrefab) {
        return OutlinerRejected(target, CommandIssue::InvalidTarget);
    }

    target.document->NotifyEditRefused(CommandIssue::PlacedPrefabAttachment);
    return OutlinerRejected(target, CommandIssue::PlacedPrefabAttachment);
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

CommandResult OutlinerFinishScope(const OutlinerEditTarget& target, uint64 transactionId,
                                  CommandResult last) noexcept {
    return FinishCommandScope(*target.commands, target.document->Id(), transactionId, last,
                              "edit actors in the Outliner");
}

// 스키마 이름 칸을 글자로 본다(Outliner 행 이름과 같은 규칙).
StringView OutlinerLabelSchemaText(Span<const char> text) noexcept {
    return StringView(text.Data(), text.Size());
}

// actor의 보이는 이름과 정확한 타입을 candidate에 쓴다(label, 비면 타입 도구 이름 — 없으면 타입
// 이름. MakeUniqueActorLabel과 같은 규칙).
Result<void> OutlinerDescribeCandidate(World& world, ObjectHandle actor,
                                       OutlinerAttachCandidate& candidate) noexcept {
    candidate.actor = actor;
    Result<void> named = Result<void>::Success();
    auto read = world.With<Actor>(
        actor, [&](Actor& value) noexcept { named = candidate.name.TryAssign(value.Label()); });
    if (!read) {
        return read;
    }

    if (!named) {
        return named;
    }

    auto lease = world.Objects().AcquireType(world.Access(), actor);
    if (!lease) {
        return Result<void>::Failure(lease.Error());
    }

    candidate.type = lease.Value().Id();
    if (!candidate.name.IsEmpty()) {
        return Result<void>::Success();
    }

    const auto& schema = lease.Value().Schema();
    return candidate.name.TryAssign(schema.toolName.Size() != 0
                                        ? OutlinerLabelSchemaText(schema.toolName)
                                        : OutlinerLabelSchemaText(schema.name));
}

CommandResult OutlinerFailed(const OutlinerEditTarget& target, ErrorCode error) noexcept {
    CommandResult failed;
    failed.status = CommandStatus::Failed;
    failed.error = error;
    failed.revision = target.document->Revision();
    return failed;
}

// 루트 SceneComponent root의 상대 위치를 location으로 쓴다(열린 범위 transactionId 안 — 축마다
// SetProperty 하나). location이 원점이면 쓸 것이 없어 previous를 그대로 돌려준다.
CommandResult WriteRootLocation(const OutlinerEditTarget& target, uint64 transactionId,
                                const CommandResult& previous, ObjectHandle root,
                                const Vec3d& location) noexcept {
    // 위치 축 수다(x·y·z).
    constexpr usize AxisCount = 3;
    static constexpr StringView AxisPaths[AxisCount] = {
        "relativeTransform.translation.x",
        "relativeTransform.translation.y",
        "relativeTransform.translation.z",
    };

    if (location == Vec3d::Zero()) {
        return previous;
    }

    const double axes[AxisCount] = {location.x, location.y, location.z};
    const ObjectHandle targets[] = {root};
    CommandResult last = previous;
    for (usize axis = 0; axis < AxisCount; ++axis) {
        PropertyPathBuffer path;
        if (!ParsePropertyPath(target.world->Objects(), target.world->Access(), root,
                               AxisPaths[axis], path)) {
            // SceneComponent에는 relativeTransform이 늘 있다 — 찾지 못하면 계약 위반이다.
            Log::Error(LogLevelEditor,
                       "The placed root component has no '{Field}' field; the placement is "
                       "cancelled",
                       AxisPaths[axis]);
            CommandResult unknown;
            unknown.status = CommandStatus::Rejected;
            unknown.issue = CommandIssue::UnknownField;
            unknown.revision = last.revision;
            return unknown;
        }

        FieldValue value(*target.allocator);
        value.kind = ValueKind::Float64;
        value.float64 = axes[axis];
        last = target.commands->SetProperty(OutlinerHeader(target, last.revision, transactionId),
                                            targets, path.View(), value);
        if (!last.IsSuccess()) {
            return last;
        }
    }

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

ObjectHandle OutlinerActions::ParentActor(World& world, ObjectHandle actor) noexcept {
    const auto shown = world.With<Actor>(
        actor, [](const Actor& value) noexcept { return value.OutlinerParent(); });
    // Actor가 준 handle은 이미 없는 Actor의 것일 수 있다.
    return shown && world.HasActor(shown.Value()) && !world.IsPendingDestroy(shown.Value())
               ? shown.Value()
               : AttachParentActor(world, actor);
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

        if (ParentActor(world, child) == target) {
            return ActorAttachCheck::AlreadyAttached;
        }
    }

    return ActorAttachCheck::Allowed;
}

ActorAttachCheck OutlinerActions::CheckDetach(World& world,
                                              Span<const ObjectHandle> dragged) noexcept {
    ActorAttachCheck found = ActorAttachCheck::NotAttached;
    for (const ObjectHandle child : dragged) {
        const ActorAttachCheck check = CheckDetachActor(world, child);
        // 하나라도 prefab 인스턴스의 것이면 전체를 거부한다.
        if (check == ActorAttachCheck::PlacedPrefab) {
            return check;
        }

        if (check == ActorAttachCheck::Allowed) {
            found = check;
        }
    }

    return found;
}

CommandResult OutlinerActions::Attach(const OutlinerEditTarget& target, uint64 revision,
                                      Span<const ObjectHandle> dragged,
                                      ObjectHandle parent) noexcept {
    if (!target.IsValid()) {
        return OutlinerRejected(target, CommandIssue::UnknownDocument);
    }

    if (const ActorAttachCheck check = CheckAttach(*target.world, dragged, parent);
        check != ActorAttachCheck::Allowed) {
        return OutlinerAttachRejected(target, check);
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

    if (const ActorAttachCheck check = CheckDetach(*target.world, dragged);
        check != ActorAttachCheck::Allowed) {
        return OutlinerAttachRejected(target, check);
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

bool OutlinerActions::IsLevelActor(World& world, ObjectHandle level, ObjectHandle actor) noexcept {
    if (actor.IsNull() || world.IsPendingDestroy(actor)) {
        return false;
    }

    auto borrowed = world.Resolve<Actor>(actor);
    if (!borrowed) {
        return false;
    }

    auto resolved = borrowed.Value().Get();
    if (!resolved || IsHiddenActor(world, actor)) {
        return false;
    }

    const ObjectHandle owner = level.IsNull() ? world.PersistentLevel() : level;
    return ShowsAllLevels(world) || resolved.Value()->GetLevel() == owner;
}

bool OutlinerActions::ShowsAllLevels(const World& world) noexcept {
    return world.Kind() == WorldKind::Tryout;
}

bool OutlinerEditTarget::AllowsStructure() const noexcept {
    return IsValid() && document->Gate() == nullptr;
}

bool OutlinerActions::IsHiddenActor(World& world, ObjectHandle actor) noexcept {
    // 레벨 스크립트는 골라지고 제 항목이 있어 IsListedInEditor로는 가를 수 없다.
    if (world.Resolve<LevelScript>(actor)) {
        return true;
    }

    const auto listed = IsListedInEditor(world, actor);
    return listed && !listed.Value();
}

Result<void> OutlinerActions::AttachCandidates(Allocator& allocator, World& world,
                                               ObjectHandle level,
                                               Span<const ObjectHandle> selected, StringView filter,
                                               Array<OutlinerAttachCandidate>& out) noexcept {
    out.Clear();
    if (selected.IsEmpty()) {
        return Result<void>::Success();
    }

    Result<void> collected = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!collected || !IsLevelActor(world, level, actor) ||
            CheckAttach(world, selected, actor) != ActorAttachCheck::Allowed) {
            return;
        }

        OutlinerAttachCandidate candidate(allocator);
        if (collected = OutlinerDescribeCandidate(world, actor, candidate); !collected) {
            return;
        }

        if (!filter.IsEmpty() && !candidate.name.View().Contains(filter)) {
            return;
        }

        collected = out.TryPushBack(Move(candidate));
    });
    if (!collected) {
        out.Clear();
        return collected;
    }

    auto sorted = SortByShownText(
        out.View(), CurrentTextContext(),
        [](const OutlinerAttachCandidate& candidate, ShownTextKey& key) noexcept {
            auto added = key.Append(candidate.name.View());
            if (added) {
                added = key.AppendNumber(candidate.actor.registry);
            }

            if (added) {
                added = key.AppendNumber(candidate.actor.slot);
            }

            return added ? key.AppendNumber(candidate.actor.generation) : Move(added);
        });
    if (!sorted) {
        out.Clear();
    }

    return sorted;
}

namespace {

// 놓은 Actor의 루트 컴포넌트나 Actor 자신(item.isActorField)의 item.rootField에 item.asset을
// 쓴다(같은 범위). 루트가 없거나 그 필드가 없으면 계약 위반이라 Error 뒤 Rejected·UnknownField다.
CommandResult WritePlacedAsset(const OutlinerEditTarget& target, uint64 transactionId,
                               const CommandResult& previous, ObjectHandle actor,
                               const OutlinerAssetPlacement& item) noexcept {
    const ObjectHandle owner = item.isActorField ? actor : OutlinerRootOf(*target.world, actor);
    PropertyPathBuffer path;
    if (owner.IsNull() || !ParsePropertyPath(target.world->Objects(), target.world->Access(), owner,
                                             item.rootField, path)) {
        Log::Error(LogLevelEditor,
                   "The placed actor has no '{Field}' field on its {Owner}; the placement is "
                   "cancelled",
                   item.rootField,
                   item.isActorField ? StringView("actor") : StringView("root component"));
        CommandResult unknown;
        unknown.status = CommandStatus::Rejected;
        unknown.issue = CommandIssue::UnknownField;
        unknown.revision = previous.revision;
        return unknown;
    }

    FieldValue value(*target.allocator);
    value.kind = ValueKind::SoftObjectReference;
    value.guid = item.asset.value;
    const ObjectHandle targets[] = {owner};
    return target.commands->SetProperty(OutlinerHeader(target, previous.revision, transactionId),
                                        targets, path.View(), value);
}

// 놓은 Actor를 현재 폴더에 넣는다(46.6절 — UE EActorEditorContextAction::ApplyContext, 같은 범위).
// 현재 폴더가 없으면 previous 그대로다.
CommandResult PutInCurrentFolder(const OutlinerEditTarget& target, const CommandResult& previous,
                                 ObjectHandle actor) noexcept {
    const ActorFolderTarget folders{.allocator = target.allocator,
                                    .world = target.world,
                                    .document = target.document,
                                    .commands = target.commands,
                                    .structure = target.structure,
                                    .level = target.level};
    ActorFolderTree tree(*target.allocator);
    if (auto read = tree.Read(*target.world, target.level); !read) {
        CommandResult failed;
        failed.status = CommandStatus::Failed;
        failed.error = read.Error();
        failed.revision = previous.revision;
        return failed;
    }

    const Guid current = ActorFolders::Current(*target.document, tree);
    if (current == Guid{}) {
        CommandResult unchanged;
        unchanged.revision = previous.revision;
        return unchanged;
    }

    const ObjectHandle actors[] = {actor};
    return ActorFolders::MoveTo(folders, previous.revision, current, actors, {});
}

// item의 Actor 하나를 열린 범위 transactionId 안에서 놓는다(label·에셋·현재 폴더까지). 성공하면
// 결과의 created가 새 Actor다. 실패는 그 단계의 결과다(범위는 부른 쪽이 닫는다).
CommandResult PlaceOne(const OutlinerEditTarget& target, uint64 transactionId,
                       const CommandResult& previous, const OutlinerAssetPlacement& item,
                       const Vec3d& location) noexcept {
    // label은 Spawn 전에 정한다(새 Actor는 아직 World에 없다 — UE는 새 Actor를 ignore로 준다).
    FieldValue label(*target.allocator);
    label.kind = ValueKind::Utf8String;
    if (auto made = MakeUniqueActorLabel(*target.world, item.labelBase, {}, label.string); !made) {
        if (made.Error() == ErrorCode::InvalidArgument) {
            return OutlinerRejected(target, CommandIssue::InvalidValue);
        }

        Log::Error(LogLevelEditor, "The label of the placed actor could not be made ({Error})",
                   ErrorCodeName(made.Error()));
        return OutlinerFailed(target, made.Error());
    }

    // 편집 중인 레벨의 location에 둔다(비면 영구 Level — Outliner는 열린 레벨만 보인다).
    Transform at;
    at.rotation = item.rotation;
    at.translation = location;
    at.scale = PlacementInitialScale(item.actor);
    const SpawnParams params = SpawnParams::At(at, target.level);
    CommandResult last = target.structure->SpawnActor(
        OutlinerHeader(target, previous.revision, transactionId), item.actor, params, false);
    if (!last.IsSuccess()) {
        return last;
    }

    const ObjectHandle actor = last.created;
    // Empty Actor는 루트 SceneComponent와 함께 만든다(UE UActorFactoryEmptyActor). 루트가 Spawn
    // 뒤에 생기므로 위치는 루트 상대 위치로 쓴다(37.12절 8).
    if (item.actor == ObjectTypeIdOf<Actor>()) {
        last = target.structure->AddComponent(OutlinerHeader(target, last.revision, transactionId),
                                              actor, ObjectTypeIdOf<SceneComponent>());
        if (last.IsSuccess()) {
            last = WriteRootLocation(target, transactionId, last, last.created, location);
        }

        if (!last.IsSuccess()) {
            return last;
        }
    }

    if (!item.asset.IsNull()) {
        last = WritePlacedAsset(target, transactionId, last, actor, item);
        if (!last.IsSuccess()) {
            return last;
        }
    }

    PropertyPathBuffer path;
    if (!ParsePropertyPath(target.world->Objects(), target.world->Access(), actor,
                           Actor::LabelFieldName, path)) {
        // Actor에는 label 필드가 늘 있다 — 찾지 못하면 계약 위반이다.
        Log::Error(LogLevelEditor,
                   "The placed actor has no '{Field}' field; the placement is "
                   "cancelled",
                   Actor::LabelFieldName);
        CommandResult unknown;
        unknown.status = CommandStatus::Rejected;
        unknown.issue = CommandIssue::UnknownField;
        unknown.revision = last.revision;
        return unknown;
    }

    const ObjectHandle targets[] = {actor};
    last = target.commands->SetProperty(OutlinerHeader(target, last.revision, transactionId),
                                        targets, path.View(), label);
    if (last.IsSuccess()) {
        last = PutInCurrentFolder(target, last, actor);
    }

    last.created = last.IsSuccess() ? actor : ObjectHandle{};
    return last;
}

} // namespace

CommandResult OutlinerActions::PlaceActor(const OutlinerEditTarget& target, uint64 revision,
                                          TypeId type, StringView typeName, const Vec3d& location,
                                          bool tryoutRunning) noexcept {
    const OutlinerAssetPlacement items[] = {{.actor = type, .labelBase = typeName}};
    return PlaceAll(target, revision, items, location, tryoutRunning, PlaceTitle);
}

CommandResult OutlinerActions::PlaceAssetActors(const OutlinerEditTarget& target, uint64 revision,
                                                Span<const OutlinerAssetPlacement> items,
                                                const Vec3d& location, bool tryoutRunning,
                                                StringView title) noexcept {
    for (const OutlinerAssetPlacement& item : items) {
        if (item.asset.IsNull() || item.rootField.IsEmpty()) {
            return OutlinerRejected(target, CommandIssue::InvalidValue);
        }
    }

    return PlaceAll(target, revision, items, location, tryoutRunning, title);
}

CommandResult OutlinerActions::PlaceAll(const OutlinerEditTarget& target, uint64 revision,
                                        Span<const OutlinerAssetPlacement> items,
                                        const Vec3d& location, bool tryoutRunning,
                                        StringView title) noexcept {
    if (!target.IsValid()) {
        return OutlinerRejected(target, CommandIssue::UnknownDocument);
    }

    if (items.Size() == 0) {
        return OutlinerRejected(target, CommandIssue::NoTargets);
    }

    if (tryoutRunning) {
        return OutlinerRejected(target, CommandIssue::NotPermitted);
    }

    if (!location.IsFinite()) {
        return OutlinerRejected(target, CommandIssue::InvalidValue);
    }

    Array<ObjectHandle> actors(*target.allocator);
    if (auto reserved = actors.TryReserve(items.Size()); !reserved) {
        return OutlinerFailed(target, reserved.Error());
    }

    const CommandResult begun =
        target.commands->BeginTransaction(OutlinerHeader(target, revision), title);
    if (!begun.IsSuccess()) {
        return begun;
    }

    CommandResult last = begun;
    for (const OutlinerAssetPlacement& item : items) {
        last = PlaceOne(target, begun.transactionId, last, item, location);
        if (!last.IsSuccess()) {
            return OutlinerFinishScope(target, begun.transactionId, last);
        }

        // 자리는 앞에서 잡아 실패하지 않는다.
        (void)actors.TryPushBack(last.created);
    }

    const ObjectHandle created = last.created;
    last = target.commands->Select(OutlinerHeader(target, last.revision, begun.transactionId),
                                   {.mode = SelectionMode::Replace, .handles = actors.View()});
    if (last.IsSuccess()) {
        last.created = created;
    }

    return OutlinerFinishScope(target, begun.transactionId, last);
}

} // namespace rocks::editor
