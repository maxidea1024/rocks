#include <EditorBackend/WorldEditing/WorldCommands.h>

#include "../Commands/CommandValidation.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>

namespace rocks::editor {

namespace {

// 구조 명령이 여는 범위 이름이다(18.6절 명령 표).
constexpr StringView SpawnActorTitle = "Spawn Actor";
constexpr StringView AddComponentTitle = "Add Component";
constexpr StringView DeleteTitle = "Delete";
constexpr StringView AttachTitle = "Attach";
constexpr StringView DetachTitle = "Detach";

// 18.6절 1–4단계와 문서 종류다(구조 명령은 World 문서만 받는다).
bool CheckWorldDocument(const EditDocuments& documents, const CommandHeader& header,
                        WorldDocument*& world, CommandResult& result) noexcept {
    EditDocument* document = nullptr;
    if (!CheckDocument(documents, header, true, document, result)) {
        return false;
    }

    world = document->AsWorldDocument();
    if (world == nullptr) {
        Reject(result, CommandIssue::UnsupportedDocument);
        return false;
    }

    return true;
}

// 선택을 바꿀 명령은 범위를 열기 전에 문서의 선택 진입을 본다(거부가 통지를 내지 않게).
bool CheckSelectEntry(const EditDocument& document, CommandResult& result) noexcept {
    if (auto entry = document.CheckSelectionEntry(); !entry) {
        Reject(result, EntryIssue(entry.Error()), NoTargetIndex, entry.Error());
        return false;
    }

    return true;
}

// 만든 객체로 선택을 바꾼다. 실패하면 Failed다(생성은 기록에 남는다).
void SelectCreated(EditDocument& document, ObjectHandle created, CommandResult& result) noexcept {
    const ObjectHandle pick[] = {created};
    auto applied = document.Selection().Apply({SelectionMode::Replace, pick});
    if (!applied) {
        Fail(result, applied.Error());
        return;
    }

    result.selection = applied.Value();
}

// handle이 이 World의 SceneComponent인지다(아니면 그 대상을 InvalidTarget으로 거부한다).
bool CheckSceneComponent(World& world, ObjectHandle object, uint32 index,
                         CommandResult& result) noexcept {
    auto scene = world.With<SceneComponent>(object, [](SceneComponent&) noexcept { return true; });
    if (!scene) {
        Reject(result, CommandIssue::InvalidTarget, index, scene.Error());
        return false;
    }

    return true;
}

// 지울 수 있는 Component면 owner에 소유 Actor를 두고 참이다. 루트·선언 subobject면
// InvalidTarget이다 (17장 삭제 규칙 — 선택을 바꾸기 전에 거른다).
bool CheckDeletableComponent(World& world, ObjectHandle component, uint32 index,
                             ObjectHandle& owner, CommandResult& result) noexcept {
    auto origin = world.Objects().GetOrigin(world.Access(), component);
    auto found = world.With<Component>(component,
                                       [](Component& value) noexcept { return value.GetOwner(); });
    if (!origin || !found) {
        Reject(result, CommandIssue::InvalidTarget, index,
               !origin ? origin.Error() : found.Error());
        return false;
    }

    owner = found.Value();
    auto root =
        world.With<Actor>(owner, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        Reject(result, CommandIssue::InvalidTarget, index, root.Error());
        return false;
    }

    if (origin.Value() == ObjectOrigin::ClassSubobject || root.Value() == component) {
        Reject(result, CommandIssue::InvalidTarget, index, ErrorCode::Unsupported);
        return false;
    }

    return true;
}

} // namespace

WorldCommands::WorldCommands(Allocator& allocator, EditDocuments& documents) noexcept
    : allocator_(allocator), documents_(documents) {
}

CommandResult WorldCommands::SpawnActor(const CommandHeader& header, TypeId type,
                                        const SpawnParams& params, bool select) noexcept {
    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result) ||
        (select && !CheckSelectEntry(*document, result)) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    auto begun = history.Begin(SpawnActorTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    auto spawned = SpawnActorRecorded(history, document->GetWorld(), type, params);
    if (!spawned) {
        Fail(result, spawned.Error());
    } else {
        result.created = spawned.Value();
        if (select) {
            SelectCreated(*document, spawned.Value(), result);
        }
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

CommandResult WorldCommands::AddComponent(const CommandHeader& header, ObjectHandle actor,
                                          TypeId type, bool select) noexcept {
    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    World& world = document->GetWorld();
    const ObjectHandle targets[] = {actor};
    if (!CheckTargets(*document, history.Registry(), history.Access(), targets, result)) {
        return result;
    }

    if (!world.HasActor(actor)) {
        Reject(result, CommandIssue::InvalidTarget, 0);
        return result;
    }

    if ((select && !CheckSelectEntry(*document, result)) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    auto begun = history.Begin(AddComponentTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    auto added = AddComponentRecorded(history, world, actor, type);
    if (!added) {
        Fail(result, added.Error());
    } else {
        result.created = added.Value();
        if (select) {
            SelectCreated(*document, added.Value(), result);
        }
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

CommandResult WorldCommands::DestroyObjects(const CommandHeader& header,
                                            Span<const ObjectHandle> objects) noexcept {
    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    World& world = document->GetWorld();
    if (!CheckTargets(*document, history.Registry(), history.Access(), objects, result)) {
        return result;
    }

    // 분류: Actor, Component(소유 Actor와 함께). 중복은 처음 것만 쓴다.
    Array<ObjectHandle> actors(allocator_);
    Array<ObjectHandle> components(allocator_);
    Array<ObjectHandle> owners(allocator_);
    HashSet<ObjectHandle> seen(allocator_);
    if (auto reserved = seen.Reserve(objects.Size()); !reserved) {
        Fail(result, reserved.Error());
        return result;
    }

    for (uint32 index = 0; index < objects.Size(); ++index) {
        const ObjectHandle object = objects[index];
        auto added = seen.Add(object);
        if (!added) {
            Fail(result, added.Error());
            return result;
        }

        if (added.Value() != InsertOutcome::Inserted) {
            continue;
        }

        if (world.HasActor(object)) {
            if (auto pushed = actors.TryPushBack(object); !pushed) {
                Fail(result, pushed.Error());
                return result;
            }

            continue;
        }

        ObjectHandle owner{};
        if (!CheckDeletableComponent(world, object, index, owner, result)) {
            return result;
        }

        if (auto pushed = components.TryPushBack(object); !pushed) {
            Fail(result, pushed.Error());
            return result;
        }

        if (auto pushed = owners.TryPushBack(owner); !pushed) {
            Fail(result, pushed.Error());
            return result;
        }
    }

    if (CheckSelectEntry(*document, result) == false || CheckRevision(header, *document, result)) {
        return result;
    }

    // 목록 정리: 지울 Actor의 Component는 Actor 삭제가 함께 지운다(빼지 않으면 소유 Actor의
    // PendingDestroy로 Component 삭제가 InvalidArgument다).
    HashSet<ObjectHandle> actorSet(allocator_);
    Result<void> prepared = actorSet.Reserve(actors.Size());
    for (usize index = 0; prepared && index < actors.Size(); ++index) {
        auto added = actorSet.Add(actors[index]);
        prepared = added ? Result<void>::Success() : Result<void>::Failure(added.Error());
    }

    Array<ObjectHandle> kept(allocator_);
    for (usize index = 0; prepared && index < components.Size(); ++index) {
        if (!actorSet.Contains(owners[index])) {
            prepared = kept.TryPushBack(components[index]);
        }
    }

    // 선택 해제 목록: 지울 객체와 그 Inner(부분 트리). 승격되어 남는 부착 자식은 Inner가 아니라
    // 그대로 남는다(17.3절).
    Array<ObjectHandle> removed(allocator_);
    for (usize index = 0; prepared && index < actors.Size(); ++index) {
        prepared = world.CollectSubtree(actors[index], removed);
    }

    for (usize index = 0; prepared && index < kept.Size(); ++index) {
        prepared = world.CollectSubtree(kept[index], removed);
    }

    Array<ObjectHandle> previous(allocator_);
    if (prepared) {
        prepared = previous.TryAppend(document->Selection().Elements());
    }

    if (!prepared) {
        Fail(result, prepared.Error());
        result.revision = document->Revision();
        return result;
    }

    const bool topLevel = history.Depth() == 0;
    auto begun = history.Begin(DeleteTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    auto deselected = document->Selection().Apply({SelectionMode::Remove, removed.View()});
    Result<void> destroyed =
        deselected ? Result<void>::Success() : Result<void>::Failure(deselected.Error());
    if (deselected) {
        result.selection = deselected.Value();
    }

    if (destroyed && !actors.IsEmpty()) {
        destroyed = DestroyActorsRecorded(history, world, actors.View());
    }

    if (destroyed && !kept.IsEmpty()) {
        destroyed = DestroyComponentsRecorded(history, world, kept.View());
    }

    if (!destroyed) {
        Fail(result, destroyed.Error());
        if (topLevel) {
            // 깊이 0에서 연 범위다 — 선택까지 함께 되돌린다.
            auto canceled = history.Cancel(begun.Value());
            if (canceled) {
                result.revision = document->Revision();
                return result;
            }

            Log::Error(LogEditorBackend,
                       "A failed delete could not cancel its transaction ({Error}); what was "
                       "deleted stays recorded for undo",
                       ErrorCodeName(canceled.Error()));
        } else if (deselected) {
            // 중첩된 범위다 — 선택을 앞 목록으로 되돌린다(같은 선택 단계에 합쳐진다).
            if (auto restored =
                    document->Selection().Apply({SelectionMode::Replace, previous.View()});
                !restored) {
                Log::Warning(LogEditorBackend,
                             "A failed delete could not restore the selection ({Error})",
                             ErrorCodeName(restored.Error()));
            }
        }
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

CommandResult WorldCommands::Attach(const CommandHeader& header, ObjectHandle child,
                                    ObjectHandle parent, const AttachmentRules& rules,
                                    StringView socket) noexcept {
    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    World& world = document->GetWorld();
    const ObjectHandle targets[] = {child, parent};
    if (!CheckTargets(*document, history.Registry(), history.Access(), targets, result) ||
        !CheckSceneComponent(world, child, 0, result) ||
        !CheckSceneComponent(world, parent, 1, result) ||
        CheckRevision(header, *document, result)) {
        return result;
    }

    auto begun = history.Begin(AttachTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    if (auto attached = AttachRecorded(history, world, child, parent, rules, socket); !attached) {
        Fail(result, attached.Error());
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

CommandResult WorldCommands::Detach(const CommandHeader& header, ObjectHandle child,
                                    AttachmentRule rule) noexcept {
    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    World& world = document->GetWorld();
    const ObjectHandle targets[] = {child};
    if (!CheckTargets(*document, history.Registry(), history.Access(), targets, result) ||
        !CheckSceneComponent(world, child, 0, result) || CheckRevision(header, *document, result)) {
        return result;
    }

    auto begun = history.Begin(DetachTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

    if (auto detached = DetachRecorded(history, world, child, rule); !detached) {
        Fail(result, detached.Error());
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

} // namespace rocks::editor
