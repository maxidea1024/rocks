#include <EditorBackend/WorldEditing/WorldCommands.h>

#include "../Commands/CommandValidation.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorBackend/WorldEditing/WorldSettingsActorCheck.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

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

// 구조 명령은 select와 관계없이 범위를 열기 전에 문서의 진입 검사를 본다(World 문서는
// CheckSettle — 구조 진입과 선택 변경이 같은 조건이다). 거부가 범위를 열지 않아 통지를 내지 않고,
// 같은 원인이 인자에 따라 Rejected·Failed로 갈리지 않는다.
bool CheckStructuralEntry(const EditDocument& document, CommandResult& result) noexcept {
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

// 대상 조회 오류의 이유다. 타입이 다른 것만 InvalidTarget이고, 처리 중 Registry(Busy)·사라진
// 대상·종료는 그 이유다.
CommandIssue TargetLookupIssue(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::Busy:
        return CommandIssue::Busy;
    case ErrorCode::ShuttingDown:
        return CommandIssue::ShuttingDown;
    case ErrorCode::StaleHandle:
    case ErrorCode::Destroyed:
        return CommandIssue::StaleTarget;
    default:
        return CommandIssue::InvalidTarget;
    }
}

// handle이 이 World의 SceneComponent인지다(타입이 다르면 그 대상을 InvalidTarget으로 거부한다).
bool CheckSceneComponent(World& world, ObjectHandle object, uint32 index,
                         CommandResult& result) noexcept {
    auto scene = world.With<SceneComponent>(object, [](SceneComponent&) noexcept { return true; });
    if (!scene) {
        Reject(result, TargetLookupIssue(scene.Error()), index, scene.Error());
        return false;
    }

    return true;
}

// Component의 소유 Actor를 owner에 둔다(Component가 아니면 InvalidTarget).
bool FindComponentOwner(World& world, ObjectHandle component, uint32 index, ObjectHandle& owner,
                        CommandResult& result) noexcept {
    auto found = world.With<Component>(component,
                                       [](Component& value) noexcept { return value.GetOwner(); });
    if (!found) {
        Reject(result, TargetLookupIssue(found.Error()), index, found.Error());
        return false;
    }

    owner = found.Value();
    return true;
}

// WorldSettings 거부 Warning 원문이다(41장 41.5절 2 — 삭제는 UE CanDeleteSelectedActor 문구).
constexpr char UndeletableWorldSettingsText[] = "Can't delete or replace a level's world settings.";
constexpr char UnspawnableWorldSettingsText[] =
    "A level's world settings are created with the level and can't be spawned.";
constexpr char NoWorldSettingsComponentsText[] =
    "Can't add components to a level's world settings.";

// 명령 대상 Actor의 WorldSettings 판정이다.
enum class SettingsTargetCheck : uint8 {
    NotSettings,
    // InvalidTarget 거부를 채웠다(부르는 쪽이 Warning을 남긴다).
    Settings,
    // 판정 오류로 Failed를 채웠다("아님"으로 바꾸지 않는다 — 41장 41.5절 0).
    Failed
};

SettingsTargetCheck CheckSettingsTarget(World& world, ObjectHandle actor, uint32 index,
                                        CommandResult& result) noexcept {
    auto settings = IsWorldSettingsActor(world, actor);
    if (!settings) {
        Fail(result, settings.Error());
        return SettingsTargetCheck::Failed;
    }

    if (settings.Value()) {
        Reject(result, CommandIssue::InvalidTarget, index, ErrorCode::InvalidArgument);
        return SettingsTargetCheck::Settings;
    }

    return SettingsTargetCheck::NotSettings;
}

// 소유 Actor를 지우지 않는 Component가 지울 수 있는 것인지다. 루트·선언 subobject면
// InvalidTarget이다 (17장 삭제 규칙 — 선택을 바꾸기 전에 거른다).
bool CheckDeletableComponent(World& world, ObjectHandle component, ObjectHandle owner, uint32 index,
                             CommandResult& result) noexcept {
    auto origin = world.Objects().GetOrigin(world.Access(), component);
    if (!origin) {
        Reject(result, TargetLookupIssue(origin.Error()), index, origin.Error());
        return false;
    }

    auto root =
        world.With<Actor>(owner, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root) {
        Reject(result, TargetLookupIssue(root.Error()), index, root.Error());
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
    if (!CheckWorldDocument(documents_, header, document, result)) {
        return result;
    }

    // Level의 WorldSettings는 World가 Level과 함께 만든다(41장 41.5절 2 — 떠도는 WorldSettings는
    // 고를 수도 지울 수도 없다). 모르는 형은 아래 생성이 거부한다.
    TransactionHistory& history = document->History();
    auto settingsType = history.Registry().Types().IsA(type, ObjectTypeIdOf<WorldSettings>());
    if (settingsType && settingsType.Value()) {
        Log::Warning(LogEditorBackend, UnspawnableWorldSettingsText);
        Reject(result, CommandIssue::InvalidValue, NoTargetIndex, ErrorCode::InvalidArgument);
        return result;
    }

    if (!CheckStructuralEntry(*document, result) || CheckRevision(header, *document, result)) {
        return result;
    }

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

    // WorldSettings에는 Component를 붙이지 않는다(41장 41.5절 2 — UE Details에도 없다).
    const SettingsTargetCheck check = CheckSettingsTarget(world, actor, 0, result);
    if (check == SettingsTargetCheck::Settings) {
        Log::Warning(LogEditorBackend, NoWorldSettingsComponentsText);
    }

    if (check != SettingsTargetCheck::NotSettings) {
        return result;
    }

    if (!CheckStructuralEntry(*document, result) || CheckRevision(header, *document, result)) {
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

    // 1차 분류: 중복은 처음 것만 쓰고, Actor와 나머지(색인)를 나눈다.
    Array<ObjectHandle> actors(allocator_);
    Array<uint32> others(allocator_);
    HashSet<ObjectHandle> actorSet(allocator_);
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

        const bool actor = world.HasActor(object);
        // Level의 WorldSettings는 지우지 않는다 — 일부만 지워지지 않게 쓰기 전에 전체를 본다(41장
        // 41.5절 2, UE CanDeleteSelectedActor).
        if (actor) {
            const SettingsTargetCheck check = CheckSettingsTarget(world, object, index, result);
            if (check == SettingsTargetCheck::Settings) {
                Log::Warning(LogEditorBackend, UndeletableWorldSettingsText);
            }

            if (check != SettingsTargetCheck::NotSettings) {
                return result;
            }
        }

        Result<void> pushed = actor ? actors.TryPushBack(object) : others.TryPushBack(index);
        if (pushed && actor) {
            auto inserted = actorSet.Add(object);
            pushed = inserted ? Result<void>::Success() : Result<void>::Failure(inserted.Error());
        }

        if (!pushed) {
            Fail(result, pushed.Error());
            return result;
        }
    }

    // 2차: Component. 지울 Actor의 Component는 검사 없이 뺀다 — Actor 삭제가 함께 지우고(빼지
    // 않으면 소유 Actor의 PendingDestroy로 Component 삭제가 InvalidArgument다), Actor와 그 루트를
    // 함께 고른 Delete도 받는다.
    Array<ObjectHandle> kept(allocator_);
    for (const uint32 index : others) {
        ObjectHandle owner{};
        if (!FindComponentOwner(world, objects[index], index, owner, result)) {
            return result;
        }

        if (actorSet.Contains(owner)) {
            continue;
        }

        if (!CheckDeletableComponent(world, objects[index], owner, index, result)) {
            return result;
        }

        if (auto pushed = kept.TryPushBack(objects[index]); !pushed) {
            Fail(result, pushed.Error());
            return result;
        }
    }

    if (!CheckStructuralEntry(*document, result) || CheckRevision(header, *document, result)) {
        return result;
    }

    Result<void> prepared = Result<void>::Success();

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
        // 실패면 선택 결과를 싣지 않는다(아래에서 선택을 되돌린다).
        result.selection = SelectionOutcome{};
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
        }

        if (deselected) {
            // 중첩된 범위이거나 Cancel이 실패했다 — 선택을 앞 목록으로 되돌린다(지워진 객체는
            // 건너뛴다). 삭제 기록이 없으면 같은 선택 단계에 합쳐지고, Actor 삭제 뒤 Component
            // 삭제가 실패했으면 새 선택 단계다 — 앞서 성공한 삭제는 범위에 남는다("쓴 것은
            // 남는다").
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
        !CheckStructuralEntry(*document, result) || CheckRevision(header, *document, result)) {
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
        !CheckSceneComponent(world, child, 0, result) || !CheckStructuralEntry(*document, result) ||
        CheckRevision(header, *document, result)) {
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
