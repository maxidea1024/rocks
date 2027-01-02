#include <EditorBackend/WorldEditing/ActorFolders.h>

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ActorFolderWrite.h"
#include "ActorLabelText.h"
#include "PlacedPrefabStructure.h"

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Text/StringBuilder.h>
#include <EditorBackend/Commands/CommandScope.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/ActorFolderSources.h>
#include <EditorBackend/WorldEditing/LevelScriptActorCheck.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <EditorBackend/WorldEditing/PlacedPrefabListing.h>
#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <World/Actor.generated.h>
#include <World/Level.generated.h>

namespace rocks::editor {

namespace {

// 폴더 글 버퍼의 기본 크기다.
constexpr usize FolderTextBytes = 320;
// 이름 끝 숫자로 읽는 최대 자릿수다(넘으면 끝 숫자가 없는 것으로 본다).
constexpr usize FolderNameMaxIndexDigits = 9;

using FolderText = StringBuilder<FolderTextBytes>;

CommandResult FolderRejected(const ActorFolderTarget& target, CommandIssue issue,
                             ErrorCode error = ErrorCode::None) noexcept {
    CommandResult rejected;
    rejected.status = CommandStatus::Rejected;
    rejected.issue = issue;
    rejected.error = error;
    rejected.revision = target.document != nullptr ? target.document->Revision() : 0;
    return rejected;
}

CommandResult FolderFailed(const ActorFolderTarget& target, ErrorCode error) noexcept {
    CommandResult failed;
    failed.status = CommandStatus::Failed;
    failed.error = error;
    failed.revision = target.document->Revision();
    return failed;
}

CommandResult FolderUnchanged(const ActorFolderTarget& target) noexcept {
    CommandResult unchanged;
    unchanged.revision = target.document->Revision();
    return unchanged;
}

ObjectHandle FolderLevel(const ActorFolderTarget& target) noexcept {
    return target.level.IsNull() ? target.world->PersistentLevel() : target.level;
}

// 이름의 끝 숫자를 뗀 앞부분과 그 숫자·자릿수다(숫자뿐인 이름은 떼지 않는다 — UE GetFolderName).
struct FolderNameParts {
    StringView prefix;
    uint64 number = 0;
    usize digits = 0;
};

FolderNameParts SplitFolderName(StringView name) noexcept {
    usize digits = 0;
    while (digits < name.ByteCount()) {
        const char at = name.Data()[name.ByteCount() - 1 - digits];
        if (at < '0' || at > '9') {
            break;
        }

        ++digits;
    }

    if (digits == 0 || digits == name.ByteCount() || digits > FolderNameMaxIndexDigits) {
        return FolderNameParts{.prefix = name};
    }

    FolderNameParts parts{.prefix = StringView(name.Data(), name.ByteCount() - digits),
                          .digits = digits};
    for (usize index = name.ByteCount() - digits; index < name.ByteCount(); ++index) {
        parts.number = parts.number * 10 + static_cast<uint64>(name.Data()[index] - '0');
    }

    return parts;
}

// prefix 뒤에 number를 digits 자리 이상으로 붙여 out에 쓴다.
Result<void> FormatFolderName(StringView prefix, uint64 number, usize digits,
                              FolderText& out) noexcept {
    out.Clear();
    if (auto appended = out.TryAppend(prefix); !appended) {
        return appended;
    }

    usize width = 1;
    for (uint64 rest = number / 10; rest != 0; rest /= 10) {
        ++width;
    }

    for (; width < digits; ++width) {
        if (auto padded = out.TryAppend("0"); !padded) {
            return padded;
        }
    }

    return out.TryAppendFormat("{}", number);
}

// parent에서 겹치지 않는 이름이다. label이 비어 있지 않고 겹치지 않으면 그대로, 겹치면 끝 번호를
// 올린다. 길이 상한을 넘으면 앞부분을 줄인다. 비면 `NewFolder1`부터다. taken은 이번 조작이 이미
// 정한 이름이고, leaving은 이번에 지울 폴더다(그 이름은 비는 것으로 본다).
Result<void> UniqueFolderName(const ActorFolderTree& tree, const Guid& parent, StringView label,
                              const Guid& ignore, Span<const String> taken,
                              const HashSet<Guid>& leaving, FolderText& out) noexcept {
    const auto isFree = [&](StringView name) noexcept {
        for (const String& other : taken) {
            if (EqualsIgnoringAsciiCase(other.View(), name)) {
                return false;
            }
        }

        for (const LevelFolder& folder : tree.Folders()) {
            if (folder.parent == parent && folder.id != ignore && !leaving.Contains(folder.id) &&
                EqualsIgnoringAsciiCase(folder.label.View(), name)) {
                return false;
            }
        }

        return true;
    };
    FolderNameParts parts{.prefix = ActorFolders::DefaultName};
    if (!label.IsEmpty()) {
        if (isFree(label)) {
            out.Clear();
            return out.TryAppend(label);
        }

        parts = SplitFolderName(label);
    }

    // 폴더 수보다 많은 번호를 볼 일이 없다(하나는 비어 있다).
    const uint64 attempts = tree.Folders().Size() + taken.Size() + 1;
    for (uint64 attempt = 0; attempt < attempts; ++attempt) {
        if (auto made =
                FormatFolderName(parts.prefix, parts.number + 1 + attempt, parts.digits, out);
            !made) {
            return made;
        }

        if (out.View().ByteCount() > Actor::MaxLabelBytes) {
            // 숫자 자리만큼 앞부분을 줄인다(Actor 이름과 같다 — ActorLabelSet::MakeUnique).
            const usize digits = out.View().ByteCount() - parts.prefix.ByteCount();
            parts.prefix = detail::CutActorLabel(parts.prefix, Actor::MaxLabelBytes - digits);
            if (auto made =
                    FormatFolderName(parts.prefix, parts.number + 1 + attempt, parts.digits, out);
                !made) {
                return made;
            }
        }

        if (isFree(out.View())) {
            return Result<void>::Success();
        }
    }

    return Result<void>::Failure(ErrorCode::AlreadyExists);
}

// 폴더 하나의 바뀔 부모와 이름이다.
struct FolderChange {
    explicit FolderChange(Allocator& allocator) noexcept : label(allocator) {
    }

    Guid id;
    Guid parent;
    String label;
};

// 한 조작의 계획이다. 폴더는 Level 필드 쓰기 하나, Actor는 Actor 필드 쓰기 하나로 쓴다.
struct FolderPlan {
    explicit FolderPlan(Allocator& allocator) noexcept
        : added(allocator), changed(allocator), removed(allocator), actors(allocator),
          actorFolders(allocator), instances(allocator), instanceFolders(allocator),
          seenInstances(allocator) {
    }

    bool HasFolders() const noexcept {
        return !added.IsEmpty() || !changed.IsEmpty() || !removed.IsEmpty();
    }

    Array<FolderChange> added;
    Array<FolderChange> changed;
    Array<Guid> removed;
    // actors[i]의 폴더를 actorFolders[i]로 쓴다.
    Array<ObjectHandle> actors;
    Array<Guid> actorFolders;
    // 놓은 prefab 인스턴스 instances[i](열쇠)의 폴더를 instanceFolders[i]로 쓴다.
    Array<Guid> instances;
    Array<Guid> instanceFolders;
    HashSet<Guid> seenInstances;
};

// 인스턴스 key를 folder로 옮기는 바뀜을 더한다. 이미 더한 인스턴스는 그대로 둔다.
Result<void> PlanInstance(const Guid& key, const Guid& folder, FolderPlan& plan) noexcept {
    auto added = plan.seenInstances.Add(key);
    if (!added) {
        return Result<void>::Failure(added.Error());
    }

    if (added.Value() != InsertOutcome::Inserted) {
        return Result<void>::Success();
    }

    auto pushed = plan.instances.TryPushBack(key);
    return pushed ? plan.instanceFolders.TryPushBack(folder) : Move(pushed);
}

Result<bool> ApplyFolders(Level& level, const FolderPlan& plan) noexcept {
    for (const FolderChange& folder : plan.added) {
        if (auto added = level.AddFolder(folder.id, folder.label.View(), folder.parent); !added) {
            return Result<bool>::Failure(added.Error());
        }
    }

    for (const FolderChange& folder : plan.changed) {
        if (auto moved = level.SetFolderParent(folder.id, folder.parent); !moved) {
            return Result<bool>::Failure(moved.Error());
        }

        if (auto named = level.SetFolderLabel(folder.id, folder.label.View()); !named) {
            return Result<bool>::Failure(named.Error());
        }
    }

    for (const Guid& id : plan.removed) {
        if (auto removed = level.RemoveFolder(id); !removed) {
            return Result<bool>::Failure(removed.Error());
        }
    }

    return Result<bool>::Success(true);
}

CommandHeader FolderHeader(const ActorFolderTarget& target, uint64 revision,
                           uint64 transactionId = 0) noexcept {
    CommandHeader header;
    header.document = target.document->Id();
    header.expectedRevision = revision;
    header.transactionId = transactionId;
    return header;
}

// 열린 범위 안에서 계획을 쓴다. last는 범위의 앞 결과다.
CommandResult WritePlan(const ActorFolderTarget& target, uint64 transactionId, CommandResult last,
                        const FolderPlan& plan) noexcept {
    World& world = *target.world;
    if (plan.HasFolders()) {
        const ObjectHandle level[] = {FolderLevel(target)};
        const Guid fields[] = {detail::LevelFoldersFieldId()};
        last = target.commands->EditFields(
            FolderHeader(target, last.revision, transactionId), level, fields,
            Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                [&world, &plan](ObjectHandle object, uint32) noexcept {
                    return world.With<Level>(object, [&plan](Level& value) noexcept {
                        return ApplyFolders(value, plan);
                    });
                }));
        if (!last.IsSuccess()) {
            return last;
        }
    }

    if (!plan.actors.IsEmpty()) {
        const Guid fields[] = {detail::ActorFolderFieldId()};
        last = target.commands->EditFields(
            FolderHeader(target, last.revision, transactionId), plan.actors.View(), fields,
            Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
                [&world, &plan](ObjectHandle object, uint32 index) noexcept {
                    return world.With<Actor>(object, [&plan, index](Actor& value) noexcept {
                        const bool changes = value.FolderId() != plan.actorFolders[index];
                        value.SetFolderId(plan.actorFolders[index]);
                        return changes;
                    });
                }));
        if (!last.IsSuccess()) {
            return last;
        }
    }

    if (!plan.instances.IsEmpty()) {
        if (auto moved =
                SetPlacedPrefabFolderRecorded(target.document->History(), world,
                                              plan.instances.View(), plan.instanceFolders.View());
            !moved) {
            return FolderFailed(target, moved.Error());
        }

        last.revision = target.document->Revision();
    }

    return last;
}

// actor와 자손의 폴더를 folder로 계획에 더한다. 놓은 인스턴스의 Actor면 인스턴스를 더한다.
Result<void> PlanActorTree(World& world, ObjectHandle actor, const Guid& folder,
                           FolderPlan& plan) noexcept {
    if (const Guid key = FindPlacedPrefab(world, actor).key; key != Guid{}) {
        return PlanInstance(key, folder, plan);
    }

    if (auto collected = detail::CollectActorTree(world, actor, plan.actors); !collected) {
        return collected;
    }

    while (plan.actorFolders.Size() < plan.actors.Size()) {
        if (auto pushed = plan.actorFolders.TryPushBack(folder); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// actor의 폴더가 부착 부모를 따르는지다. 놓은 인스턴스의 안쪽 부착은 폴더와 상관없다.
bool FollowsAttachParent(World& world, ObjectHandle actor) noexcept {
    return FindPlacedPrefab(world, actor).key == Guid{} &&
           !AttachParentActor(world, actor).IsNull();
}

// actors·folders를 검사하고 중복과 자손을 뺀다(ActorFolderSources). 이 레벨의 살아 있는 Actor·있는
// 폴더가 아니면 Rejected·InvalidTarget이다.
CommandResult GatherSources(const ActorFolderTarget& target, const ActorFolderTree& tree,
                            Span<const ObjectHandle> actors, Span<const Guid> folders,
                            ActorFolderSources& out) noexcept {
    World& world = *target.world;
    for (usize index = 0; index < actors.Size(); ++index) {
        auto level = world.With<Actor>(actors[index],
                                       [](Actor& value) noexcept { return value.GetLevel(); });
        if (!level || level.Value() != FolderLevel(target) ||
            world.IsPendingDestroy(actors[index])) {
            CommandResult rejected = FolderRejected(target, CommandIssue::InvalidTarget);
            rejected.targetIndex = static_cast<uint32>(index);
            return rejected;
        }

        // 레벨 스크립트는 Outliner에 제 자리가 있다(LevelScript 11.10절).
        auto script = IsLevelScriptActor(world, actors[index]);
        if (!script) {
            return FolderFailed(target, script.Error());
        }

        if (script.Value()) {
            CommandResult rejected = FolderRejected(target, CommandIssue::InvalidTarget);
            rejected.targetIndex = static_cast<uint32>(index);
            return rejected;
        }

        if (target.document->TargetIssue(actors[index]) != CommandIssue::None ||
            detail::PlacedEditIssue(world, actors[index]) != CommandIssue::None) {
            CommandResult rejected = FolderRejected(target, CommandIssue::PlacedPrefab);
            rejected.targetIndex = static_cast<uint32>(index);
            target.document->NotifyEditRefused(CommandIssue::PlacedPrefab);
            return rejected;
        }
    }

    for (const Guid& folder : folders) {
        if (tree.Find(folder) == nullptr) {
            return FolderRejected(target, CommandIssue::InvalidTarget);
        }
    }

    if (auto gathered = out.Gather(world, tree, actors, folders); !gathered) {
        return FolderFailed(target, gathered.Error());
    }

    return FolderUnchanged(target);
}

// folder를 parent 안으로 옮기는 바뀜을 계획에 더한다(이름이 겹치면 번호를 올린다). taken은 이번
// 조작이 그 부모에 정한 이름이고 여기서 하나 는다.
Result<void> PlanFolderMove(Allocator& allocator, const ActorFolderTree& tree,
                            const LevelFolder& folder, const Guid& parent, Array<String>& taken,
                            const HashSet<Guid>& leaving, FolderPlan& plan) noexcept {
    FolderText name(allocator);
    if (auto made = UniqueFolderName(tree, parent, folder.label.View(), folder.id, taken.View(),
                                     leaving, name);
        !made) {
        return made;
    }

    String used(allocator);
    FolderChange change(allocator);
    change.id = folder.id;
    change.parent = parent;
    if (auto assigned = change.label.TryAssign(name.View()); !assigned) {
        return assigned;
    }

    if (auto assigned = used.TryAssign(name.View()); !assigned) {
        return assigned;
    }

    if (auto pushed = taken.TryPushBack(Move(used)); !pushed) {
        return pushed;
    }

    return plan.changed.TryPushBack(Move(change));
}

// folder의 조상 수다.
uint32 FolderDepth(const ActorFolderTree& tree, const LevelFolder& folder) noexcept {
    uint32 depth = 0;
    for (const LevelFolder* at = tree.Find(folder.parent); at != nullptr;
         at = tree.Find(at->parent)) {
        ++depth;
    }

    return depth;
}

// folders를 중복 없이 부모가 자식보다 먼저 오게 out에 쓴다.
Result<void> SortFoldersByDepth(Allocator& allocator, const ActorFolderTree& tree,
                                Span<const Guid> folders, Array<const LevelFolder*>& out) noexcept {
    HashSet<Guid> seen(allocator);
    Array<const LevelFolder*> unique(allocator);
    Array<uint32> depths(allocator);
    uint32 deepest = 0;
    for (const Guid& id : folders) {
        auto added = seen.Add(id);
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() != InsertOutcome::Inserted) {
            continue;
        }

        const LevelFolder* folder = tree.Find(id);
        const uint32 depth = FolderDepth(tree, *folder);
        deepest = depth > deepest ? depth : deepest;
        auto pushed = unique.TryPushBack(folder);
        if (pushed) {
            pushed = depths.TryPushBack(depth);
        }

        if (!pushed) {
            return pushed;
        }
    }

    for (uint32 depth = 0; depth <= deepest; ++depth) {
        for (usize index = 0; index < unique.Size(); ++index) {
            if (depths[index] != depth) {
                continue;
            }

            if (auto pushed = out.TryPushBack(unique[index]); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
}

// folders의 사본을 plan.added에 더한다. ids는 원래 폴더의 새 id다.
Result<void> PlanFolderCopies(Allocator& allocator, const ActorFolderTree& tree,
                              Span<const Guid> folders, HashMap<Guid, Guid>& ids,
                              FolderPlan& plan) noexcept {
    Array<const LevelFolder*> ordered(allocator);
    if (auto sorted = SortFoldersByDepth(allocator, tree, folders, ordered); !sorted) {
        return sorted;
    }

    const HashSet<Guid> leaving(allocator);
    // 부모마다 이번에 쓴 이름이다.
    HashMap<Guid, Array<String>> taken(allocator);
    for (const LevelFolder* folder : ordered) {
        auto id = TryNewGuid();
        if (!id) {
            return Result<void>::Failure(id.Error());
        }

        FolderChange added(allocator);
        added.id = id.Value();
        const Guid* parent = ids.Find(folder->parent);
        added.parent = parent != nullptr ? *parent : folder->parent;
        Result<void> named = Result<void>::Success();
        if (parent != nullptr) {
            // 새 부모 안에는 원래 부모 안의 것만 들어가므로 이름이 겹치지 않는다.
            named = added.label.TryAssign(folder->label.View());
        } else {
            auto used = taken.FindOrAddWith(folder->parent, [&allocator]() noexcept {
                return Result<Array<String>>::Success(Array<String>(allocator));
            });
            if (!used) {
                return Result<void>::Failure(used.Error());
            }

            Array<String>& names = *used.Value().value;
            FolderText name(allocator);
            named = UniqueFolderName(tree, folder->parent, folder->label.View(), {}, names.View(),
                                     leaving, name);
            if (named) {
                named = added.label.TryAssign(name.View());
            }

            String kept(allocator);
            if (named) {
                named = kept.TryAssign(name.View());
            }

            if (named) {
                named = names.TryPushBack(Move(kept));
            }
        }

        if (!named) {
            return named;
        }

        if (auto mapped = ids.Insert(folder->id, id.Value()); !mapped) {
            return Result<void>::Failure(mapped.Error());
        }

        if (auto pushed = plan.added.TryPushBack(Move(added)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

// copies 가운데 복제한 폴더에 든 것을 새 폴더로 옮기는 바뀜을 plan에 더한다.
Result<void> PlanCopiedActors(const ActorFolderTarget& target, Span<const ObjectHandle> copies,
                              const HashMap<Guid, Guid>& ids, FolderPlan& plan) noexcept {
    World& world = *target.world;
    const ObjectHandle level = FolderLevel(target);
    for (const ObjectHandle copy : copies) {
        Guid folder;
        auto owner = world.With<Actor>(copy, [&folder](Actor& value) noexcept {
            folder = value.FolderId();
            return value.GetLevel();
        });
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        // 폴더 id는 레벨 안에서만 뜻이 있다. 붙어 있으면 부모의 폴더를 따른다(STD291).
        const Guid* moved = owner.Value() == level ? ids.Find(folder) : nullptr;
        if (moved == nullptr || !AttachParentActor(world, copy).IsNull()) {
            continue;
        }

        if (auto planned = PlanActorTree(world, copy, *moved, plan); !planned) {
            return planned;
        }
    }

    return Result<void>::Success();
}

// 범위를 열어 계획을 쓰고 닫는다.
CommandResult RunPlan(const ActorFolderTarget& target, uint64 revision, StringView title,
                      const FolderPlan& plan, StringView action) noexcept {
    const CommandResult begun =
        target.commands->BeginTransaction(FolderHeader(target, revision), title);
    if (!begun.IsSuccess()) {
        return begun;
    }

    return FinishCommandScope(*target.commands, target.document->Id(), begun.transactionId,
                              WritePlan(target, begun.transactionId, begun, plan), action);
}

} // namespace

CommandResult ActorFolders::Create(const ActorFolderTarget& target, uint64 revision,
                                   const Guid& parent, Span<const ObjectHandle> actors,
                                   Span<const Guid> folders, Guid& created) noexcept {
    created = Guid{};
    if (!target.IsValid()) {
        return FolderRejected(target, CommandIssue::UnknownDocument);
    }

    Allocator& allocator = *target.allocator;
    ActorFolderTree tree(allocator);
    if (auto read = tree.Read(*target.world, target.level); !read) {
        return FolderFailed(target, read.Error());
    }

    if (parent != Guid{} && tree.Find(parent) == nullptr) {
        return FolderRejected(target, CommandIssue::InvalidTarget);
    }

    ActorFolderSources sources(allocator);
    if (const CommandResult gathered = GatherSources(target, tree, actors, folders, sources);
        !gathered.IsSuccess()) {
        return gathered;
    }

    // 새 폴더의 조상을 새 폴더에 넣을 수 없다.
    for (const Guid& folder : sources.Folders()) {
        if (parent != Guid{} && tree.IsInside(parent, folder)) {
            return FolderRejected(target, CommandIssue::InvalidTarget);
        }
    }

    auto id = TryNewGuid();
    if (!id) {
        return FolderFailed(target, id.Error());
    }

    FolderPlan plan(allocator);
    const HashSet<Guid> leaving(allocator);
    FolderText name(allocator);
    FolderChange added(allocator);
    added.id = id.Value();
    added.parent = parent;
    Result<void> planned = UniqueFolderName(tree, parent, {}, {}, {}, leaving, name);
    if (planned) {
        planned = added.label.TryAssign(name.View());
    }

    if (planned) {
        planned = plan.added.TryPushBack(Move(added));
    }

    Array<String> taken(allocator);
    for (usize index = 0; planned && index < sources.Folders().Size(); ++index) {
        planned = PlanFolderMove(allocator, tree, *tree.Find(sources.Folders()[index]), id.Value(),
                                 taken, leaving, plan);
    }

    for (usize index = 0; planned && index < sources.Actors().Size(); ++index) {
        // 붙어 있는 Actor는 부모의 폴더를 따른다(STD291).
        if (!FollowsAttachParent(*target.world, sources.Actors()[index])) {
            planned = PlanActorTree(*target.world, sources.Actors()[index], id.Value(), plan);
        }
    }

    if (!planned) {
        return FolderFailed(target, planned.Error());
    }

    // 폴더 수 상한은 쓰기 전에 본다(기록 없이 거부).
    auto stored = target.world->With<Level>(
        FolderLevel(target), [](Level& value) noexcept { return value.Folders().Size(); });
    if (!stored) {
        return FolderFailed(target, stored.Error());
    }

    if (stored.Value() >= MaxLevelFolders) {
        return FolderRejected(target, CommandIssue::InvalidValue, ErrorCode::CapacityExceeded);
    }

    const CommandResult made = RunPlan(target, revision, CreateTitle, plan, "create a folder");
    if (made.IsSuccess()) {
        created = id.Value();
    }

    return made;
}

CommandResult ActorFolders::Rename(const ActorFolderTarget& target, uint64 revision,
                                   const Guid& folder, StringView text) noexcept {
    if (!target.IsValid()) {
        return FolderRejected(target, CommandIssue::UnknownDocument);
    }

    ActorFolderTree tree(*target.allocator);
    if (auto read = tree.Read(*target.world, target.level); !read) {
        return FolderFailed(target, read.Error());
    }

    const LevelFolder* found = tree.Find(folder);
    if (found == nullptr) {
        return FolderRejected(target, CommandIssue::InvalidTarget);
    }

    if (CheckName(tree, folder, text) != ActorFolderNameIssue::None) {
        return FolderRejected(target, CommandIssue::InvalidValue);
    }

    const StringView label = text.TrimAscii();
    if (found->label.View() == label) {
        return FolderUnchanged(target);
    }

    World& world = *target.world;
    const ObjectHandle level[] = {FolderLevel(target)};
    const Guid fields[] = {detail::LevelFoldersFieldId()};
    return target.commands->EditFields(
        FolderHeader(target, revision), level, fields,
        Delegate<Result<bool>(ObjectHandle, uint32)>::CreateLambda(
            [&world, &folder, &label](ObjectHandle object, uint32) noexcept {
                return world.With<Level>(object, [&](Level& value) noexcept -> Result<bool> {
                    if (auto named = value.SetFolderLabel(folder, label); !named) {
                        return Result<bool>::Failure(named.Error());
                    }

                    return Result<bool>::Success(true);
                });
            }),
        RenameTitle);
}

CommandResult ActorFolders::Delete(const ActorFolderTarget& target, uint64 revision,
                                   Span<const Guid> folders) noexcept {
    if (!target.IsValid()) {
        return FolderRejected(target, CommandIssue::UnknownDocument);
    }

    if (folders.IsEmpty()) {
        return FolderRejected(target, CommandIssue::NoTargets);
    }

    Allocator& allocator = *target.allocator;
    ActorFolderTree tree(allocator);
    if (auto read = tree.Read(*target.world, target.level); !read) {
        return FolderFailed(target, read.Error());
    }

    FolderPlan plan(allocator);
    HashSet<Guid> doomed(allocator);
    for (const Guid& folder : folders) {
        if (tree.Find(folder) == nullptr) {
            return FolderRejected(target, CommandIssue::InvalidTarget);
        }

        if (doomed.Contains(folder)) {
            continue;
        }

        auto added = doomed.Add(folder);
        if (!added) {
            return FolderFailed(target, added.Error());
        }

        if (auto pushed = plan.removed.TryPushBack(folder); !pushed) {
            return FolderFailed(target, pushed.Error());
        }
    }

    // 지우지 않는 가장 가까운 조상이다(없으면 맨 위).
    const auto survivor = [&](const Guid& id) noexcept {
        const LevelFolder* at = tree.Find(id);
        while (at != nullptr && doomed.Contains(at->id)) {
            at = tree.Find(at->parent);
        }

        return at != nullptr ? at->id : Guid{};
    };
    // 부모마다 이번에 정한 이름을 따로 보지 않고 함께 본다(번호가 하나 건너뛸 수 있을 뿐이다).
    Array<String> taken(allocator);
    Result<void> planned = Result<void>::Success();
    for (const LevelFolder& folder : tree.Folders()) {
        if (planned && !doomed.Contains(folder.id) && doomed.Contains(folder.parent)) {
            planned = PlanFolderMove(allocator, tree, folder, survivor(folder.parent), taken,
                                     doomed, plan);
        }
    }

    const ObjectHandle level = FolderLevel(target);
    target.world->ForEachActor([&](ObjectHandle actor) noexcept {
        // prefab 인스턴스는 배치의 폴더로 아래에서 옮긴다. 배치가 없는 인스턴스는 고칠 수 없지만
        // 그것 때문에 폴더를 지우지 못하면 안 되므로 건너뛴다. 없는 폴더를 가리키는 Actor는 맨 위에
        // 보인다.
        if (!planned || target.world->IsPendingDestroy(actor) ||
            IsPlacedPrefabObject(*target.world, actor)) {
            return;
        }

        Guid folder;
        auto owner = target.world->With<Actor>(actor, [&folder](Actor& value) noexcept {
            folder = value.FolderId();
            return value.GetLevel();
        });
        if (!owner) {
            planned = Result<void>::Failure(owner.Error());
            return;
        }

        if (owner.Value() != level || !doomed.Contains(folder)) {
            return;
        }

        planned = plan.actors.TryPushBack(actor);
        if (planned) {
            planned = plan.actorFolders.TryPushBack(survivor(folder));
        }
    });
    Array<PlacedPrefab> placed(allocator);
    if (planned) {
        planned = ListPlacedPrefabs(*target.world, level, placed);
    }

    for (const PlacedPrefab& instance : placed) {
        if (planned && doomed.Contains(instance.folder)) {
            planned = PlanInstance(instance.key, survivor(instance.folder), plan);
        }
    }

    if (!planned) {
        return FolderFailed(target, planned.Error());
    }

    return RunPlan(target, revision, DeleteTitle, plan, "delete the folders");
}

CommandResult ActorFolders::MoveTo(const ActorFolderTarget& target, uint64 revision,
                                   const Guid& parent, Span<const ObjectHandle> actors,
                                   Span<const Guid> folders) noexcept {
    if (!target.IsValid()) {
        return FolderRejected(target, CommandIssue::UnknownDocument);
    }

    if (actors.IsEmpty() && folders.IsEmpty()) {
        return FolderRejected(target, CommandIssue::NoTargets);
    }

    Allocator& allocator = *target.allocator;
    World& world = *target.world;
    ActorFolderTree tree(allocator);
    if (auto read = tree.Read(world, target.level); !read) {
        return FolderFailed(target, read.Error());
    }

    if (parent != Guid{} && tree.Find(parent) == nullptr) {
        return FolderRejected(target, CommandIssue::InvalidTarget);
    }

    ActorFolderSources sources(allocator);
    if (const CommandResult gathered = GatherSources(target, tree, actors, folders, sources);
        !gathered.IsSuccess()) {
        return gathered;
    }

    FolderPlan plan(allocator);
    const HashSet<Guid> leaving(allocator);
    Array<String> taken(allocator);
    for (const Guid& folder : sources.Folders()) {
        const ActorFolderMoveIssue issue = CheckMove(tree, folder, parent);
        if (issue == ActorFolderMoveIssue::AlreadyThere) {
            continue;
        }

        if (issue != ActorFolderMoveIssue::None && issue != ActorFolderMoveIssue::NameExists) {
            return FolderRejected(target, CommandIssue::InvalidTarget);
        }

        if (auto planned =
                PlanFolderMove(allocator, tree, *tree.Find(folder), parent, taken, leaving, plan);
            !planned) {
            return FolderFailed(target, planned.Error());
        }
    }

    for (const ObjectHandle actor : sources.Actors()) {
        if (auto planned = PlanActorTree(world, actor, parent, plan); !planned) {
            return FolderFailed(target, planned.Error());
        }
    }

    const CommandResult begun =
        target.commands->BeginTransaction(FolderHeader(target, revision), MoveTitle);
    if (!begun.IsSuccess()) {
        return begun;
    }

    // 떼기가 폴더를 옛 부모에 맞추므로(STD291) 폴더 쓰기보다 먼저다.
    CommandResult last = begun;
    for (const ObjectHandle actor : sources.Actors()) {
        if (!FollowsAttachParent(world, actor)) {
            continue;
        }

        auto root =
            world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        last = root ? target.structure->Detach(
                          FolderHeader(target, last.revision, begun.transactionId), root.Value())
                    : FolderFailed(target, root.Error());
        if (!last.IsSuccess()) {
            break;
        }
    }

    if (last.IsSuccess()) {
        last = WritePlan(target, begun.transactionId, last, plan);
    }

    return FinishCommandScope(*target.commands, target.document->Id(), begun.transactionId, last,
                              "move to the folder");
}

CommandResult ActorFolders::Duplicate(const ActorFolderTarget& target, uint64 revision,
                                      Span<const Guid> folders, Span<const ObjectHandle> copies,
                                      Array<Guid>& created) noexcept {
    created.Clear();
    if (!target.IsValid()) {
        return FolderRejected(target, CommandIssue::UnknownDocument);
    }

    if (folders.IsEmpty()) {
        return FolderRejected(target, CommandIssue::NoTargets);
    }

    Allocator& allocator = *target.allocator;
    ActorFolderTree tree(allocator);
    if (auto read = tree.Read(*target.world, target.level); !read) {
        return FolderFailed(target, read.Error());
    }

    for (const Guid& folder : folders) {
        if (tree.Find(folder) == nullptr) {
            return FolderRejected(target, CommandIssue::InvalidTarget);
        }
    }

    FolderPlan plan(allocator);
    HashMap<Guid, Guid> ids(allocator);
    Result<void> planned = PlanFolderCopies(allocator, tree, folders, ids, plan);
    if (planned) {
        planned = PlanCopiedActors(target, copies, ids, plan);
    }

    Array<Guid> made(allocator);
    for (usize index = 0; planned && index < folders.Size(); ++index) {
        planned = made.TryPushBack(*ids.Find(folders[index]));
    }

    if (!planned) {
        return FolderFailed(target, planned.Error());
    }

    // 폴더 수 상한은 쓰기 전에 본다(기록 없이 거부).
    auto stored = target.world->With<Level>(
        FolderLevel(target), [](Level& value) noexcept { return value.Folders().Size(); });
    if (!stored) {
        return FolderFailed(target, stored.Error());
    }

    if (stored.Value() + plan.added.Size() > MaxLevelFolders) {
        return FolderRejected(target, CommandIssue::InvalidValue, ErrorCode::CapacityExceeded);
    }

    const CommandResult result =
        RunPlan(target, revision, DuplicateTitle, plan, "duplicate the folders");
    if (result.IsSuccess()) {
        created = Move(made);
    }

    return result;
}

CommandResult ActorFolders::SetCurrent(const ActorFolderTarget& target, uint64 revision,
                                       const Guid& folder) noexcept {
    if (!target.IsValid()) {
        return FolderRejected(target, CommandIssue::UnknownDocument);
    }

    if (folder != Guid{}) {
        ActorFolderTree tree(*target.allocator);
        if (auto read = tree.Read(*target.world, target.level); !read) {
            return FolderFailed(target, read.Error());
        }

        if (tree.Find(folder) == nullptr) {
            return FolderRejected(target, CommandIssue::InvalidTarget);
        }
    }

    return target.structure->SetCurrentFolder(FolderHeader(target, revision), folder);
}

Guid ActorFolders::Current(EditDocument& document, const ActorFolderTree& tree) noexcept {
    const WorldDocument* world = document.AsWorldDocument();
    if (world == nullptr || tree.Find(world->CurrentFolder()) == nullptr) {
        return Guid{};
    }

    return world->CurrentFolder();
}

ActorFolderNameIssue ActorFolders::CheckName(const ActorFolderTree& tree, const Guid& folder,
                                             StringView text) noexcept {
    const StringView label = text.TrimAscii();
    if (label.IsEmpty()) {
        return ActorFolderNameIssue::Empty;
    }

    if (label.ByteCount() > Actor::MaxLabelBytes) {
        return ActorFolderNameIssue::TooLong;
    }

    for (usize index = 0; index < label.ByteCount(); ++index) {
        if (label.Data()[index] == '/' || label.Data()[index] == '\\') {
            return ActorFolderNameIssue::InvalidCharacter;
        }
    }

    const LevelFolder* found = tree.Find(folder);
    const Guid parent = found != nullptr ? found->parent : Guid{};
    return tree.FindChild(parent, label, folder) != nullptr ? ActorFolderNameIssue::AlreadyExists
                                                            : ActorFolderNameIssue::None;
}

ActorFolderMoveIssue ActorFolders::CheckMove(const ActorFolderTree& tree, const Guid& folder,
                                             const Guid& parent) noexcept {
    const LevelFolder* found = tree.Find(folder);
    if (found == nullptr || (parent != Guid{} && tree.Find(parent) == nullptr)) {
        return ActorFolderMoveIssue::UnknownFolder;
    }

    if (found->parent == parent) {
        return ActorFolderMoveIssue::AlreadyThere;
    }

    if (parent != Guid{} && tree.IsInside(parent, folder)) {
        return ActorFolderMoveIssue::IntoItself;
    }

    return tree.FindChild(parent, found->label.View(), folder) != nullptr
               ? ActorFolderMoveIssue::NameExists
               : ActorFolderMoveIssue::None;
}

Guid ActorFolders::CommonFolder(World& world, const ActorFolderTree& tree,
                                Span<const ObjectHandle> actors,
                                Span<const Guid> folders) noexcept {
    Guid common;
    bool any = false;
    // 다른 자리를 만나면 거짓이다.
    const auto merge = [&](const Guid& at) noexcept {
        const Guid place = tree.Find(at) != nullptr ? at : Guid{};
        if (any && place != common) {
            return false;
        }

        common = place;
        any = true;
        return true;
    };
    for (const ObjectHandle actor : actors) {
        if (!world.Resolve<Actor>(actor)) {
            continue;
        }

        if (!merge(ActorFolders::FolderOf(world, actor))) {
            return Guid{};
        }
    }

    for (const Guid& folder : folders) {
        const LevelFolder* found = tree.Find(folder);
        if (found != nullptr && !merge(found->parent)) {
            return Guid{};
        }
    }

    return common;
}

Guid ActorFolders::FolderOf(World& world, ObjectHandle actor) noexcept {
    if (const PlacedPrefab placed = FindPlacedPrefab(world, actor); placed.key != Guid{}) {
        return placed.folder;
    }

    auto folder = world.With<Actor>(actor, [](Actor& value) noexcept { return value.FolderId(); });
    return folder ? folder.Value() : Guid{};
}

Result<void> ActorFolders::WarnBrokenFolders(Allocator& allocator, World& world,
                                             ObjectHandle level) noexcept {
    ActorFolderTree tree(allocator);
    if (auto read = tree.Read(world, level); !read) {
        return read;
    }

    const ObjectHandle owner = level.IsNull() ? world.PersistentLevel() : level;
    usize lost = 0;
    String first(allocator);
    Result<void> checked = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (!checked) {
            return;
        }

        const Guid folder = ActorFolders::FolderOf(world, actor);
        auto seen = world.With<Actor>(actor, [&](Actor& value) noexcept -> Result<void> {
            if (value.GetLevel() != owner || folder == Guid{} || tree.Find(folder) != nullptr) {
                return Result<void>::Success();
            }

            ++lost;
            return lost == 1 ? first.TryAssign(value.Label()) : Result<void>::Success();
        });
        checked = Move(seen);
    });
    if (!checked) {
        return checked;
    }

    if (tree.IssueCount() > 0 || lost > 0) {
        Log::Warning(LogEditorBackend,
                     "The level has broken actor folders: {Folders} folders (first '{Folder}') and "
                     "{Actors} actors with an unknown folder (first '{Actor}'); they are shown at "
                     "the top of the level",
                     tree.IssueCount(), tree.FirstIssue(), lost, first.View());
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
