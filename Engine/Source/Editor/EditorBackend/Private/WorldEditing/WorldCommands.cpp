#include <EditorBackend/WorldEditing/PlacedPrefabs.h>
#include <EditorBackend/WorldEditing/WorldCommands.h>

#include <Base/Compiler.h>

#include "PlacedPrefabStructure.h"
#include "../Commands/CommandValidation.h"
#include "ActorFolderWrite.h"
#include "ActorVisibilityStep.h"
#include "CurrentFolderStep.h"

#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/WorldEditing/ActorAttachCheck.h>
#include <EditorBackend/WorldEditing/LevelScriptActorCheck.h>
#include <EditorBackend/WorldEditing/ComponentDuplicate.h>
#include <EditorBackend/WorldEditing/StructuralEdits.h>
#include <EditorBackend/WorldEditing/WorldDocument.h>
#include <EditorBackend/WorldEditing/WorldSettingsActorCheck.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/LevelScript.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/WorldSettings.generated.h>
#include <World/WorldSettings.h>

namespace rocks::editor {

namespace {

// 구조 명령이 여는 범위 이름이다(18.6절 명령 표).
constexpr StringView SpawnActorTitle = "Spawn Actor";
constexpr StringView AddComponentTitle = "Add Component";
constexpr StringView DeleteTitle = "Delete";
constexpr StringView SetLevelScriptTitle = "Set Level Script";
constexpr StringView RemoveLevelScriptTitle = "Remove Level Script";
constexpr StringView AttachTitle = "Attach";
constexpr StringView DetachTitle = "Detach";
#if ROCKS_WITH_EDITOR_DATA
constexpr StringView SetVisibilityTitle = "Set Item Visibility";
constexpr StringView MakeCurrentFolderTitle = "Make Current Folder";
constexpr StringView ClearCurrentFolderTitle = "Clear Current Folder";
#endif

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

// 레벨 스크립트 거부 Warning 원문이다(LevelScript 11.10절).
constexpr char UndeletableLevelScriptText[] =
    "A level script can't be deleted as an actor; use Remove Level Script.";
constexpr char UnspawnableLevelScriptText[] =
    "A level script belongs to its level and can't be spawned as an actor.";

#if ROCKS_WITH_EDITOR_DATA
// actors(모두 hidden의 반대)를 바꾸고 단계 하나로 기록한다. 실패하면 바꾼 것을 되돌린다.
Result<void> RecordActorsHidden(Allocator& allocator, WorldDocument& document,
                                Span<const ObjectHandle> actors, bool hidden) noexcept {
    auto made =
        UniquePtr<detail::ActorVisibilityStep>::TryMake(allocator, allocator, document, hidden);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    if (auto initialized = made.Value()->Init(actors); !initialized) {
        return initialized;
    }

    TransactionHistory& history = document.History();
    if (auto reserved = history.ReserveStructural(); !reserved) {
        return reserved;
    }

    UniquePtr<StructuralStep> step = Move(made.Value());
    Result<void> recorded = step->Apply(false);
    if (recorded) {
        recorded = history.RecordStructural(step);
    }

    if (!recorded) {
        history.CancelReservation(1);
        (void)step->Apply(true);
    }

    return recorded;
}

// 현재 폴더를 folder로 바꾸고 단계 하나로 기록한다. 실패하면 바꾸지 않는다.
Result<void> RecordCurrentFolder(Allocator& allocator, WorldDocument& document,
                                 const Guid& folder) noexcept {
    auto made = UniquePtr<detail::CurrentFolderStep>::TryMake(allocator, document,
                                                              document.CurrentFolder(), folder);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    TransactionHistory& history = document.History();
    if (auto reserved = history.ReserveStructural(); !reserved) {
        return reserved;
    }

    UniquePtr<StructuralStep> step = Move(made.Value());
    Result<void> recorded = step->Apply(false);
    if (recorded) {
        recorded = history.RecordStructural(step);
    }

    if (!recorded) {
        history.CancelReservation(1);
        (void)step->Apply(true);
    }

    return recorded;
}
#endif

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

// 지울 Actor가 지울 수 있는 것인지다. WorldSettings와 레벨 스크립트는 InvalidTarget과 Warning이다.
bool CheckDeletableActor(World& world, ObjectHandle actor, uint32 index,
                         CommandResult& result) noexcept {
    const SettingsTargetCheck check = CheckSettingsTarget(world, actor, index, result);
    if (check == SettingsTargetCheck::Settings) {
        Log::Warning(LogEditorBackend, UndeletableWorldSettingsText);
    }

    if (check != SettingsTargetCheck::NotSettings) {
        return false;
    }

    auto script = IsLevelScriptActor(world, actor);
    if (!script) {
        Fail(result, script.Error());
        return false;
    }

    if (script.Value()) {
        Log::Warning(LogEditorBackend, UndeletableLevelScriptText);
        Reject(result, CommandIssue::InvalidTarget, index, ErrorCode::InvalidArgument);
        return false;
    }

    return true;
}

// 선택에서 지울 것을 뺀 뒤 실패한 명령을 되돌린다. 깊이 0에서 연 범위(topLevel)면 취소해 선택까지
// 되돌리고 참이다(범위가 닫혔다). 중첩된 범위이거나 취소가 실패하면 선택을 앞 목록 previous로
// 되돌리고(지워진 객체는 건너뛴다) 거짓이다 — 부르는 쪽이 범위를 닫는다. 삭제 기록이 없으면 같은
// 선택 단계에 합쳐지고, 있으면 새 선택 단계다. 앞서 성공한 삭제는 범위에 남는다("쓴 것은 남는다").
bool RevertRemoval(WorldDocument& document, uint64 scope, bool topLevel, bool deselected,
                   Span<const ObjectHandle> previous, CommandResult& result) noexcept {
    // 실패면 선택 결과를 싣지 않는다(여기서 선택을 되돌린다).
    result.selection = SelectionOutcome{};
    if (topLevel) {
        auto canceled = document.History().Cancel(scope);
        if (canceled) {
            return true;
        }

        Log::Error(LogEditorBackend,
                   "A failed command could not cancel its transaction ({Error}); what it "
                   "changed stays recorded for undo",
                   ErrorCodeName(canceled.Error()));
    }

    if (deselected) {
        if (auto restored = document.Selection().Apply({SelectionMode::Replace, previous});
            !restored) {
            Log::Warning(LogEditorBackend,
                         "A failed command could not restore the selection ({Error})",
                         ErrorCodeName(restored.Error()));
        }
    }

    return false;
}

#if ROCKS_WITH_EDITOR_DATA
// 복제 명령의 끝부분이다. title 범위를 열고 make(copies)로 count개를 만든 뒤, select면
// owner(null이면 뺀다)와 사본을 고른다. 실패하면 copies를 비우고 범위를 취소한다.
template <class Make>
void RunDuplicate(WorldDocument& document, StringView title, usize count, ObjectHandle owner,
                  bool select, Array<ObjectHandle>& copies, CommandResult& result,
                  const Make& make) noexcept {
    result.revision = document.Revision();
    Array<ObjectHandle> picked(copies.GetAllocator());
    Result<void> done = copies.TryResize(count);
    if (done) {
        done = picked.TryReserve(count + 1);
    }

    TransactionHistory& history = document.History();
    const bool topLevel = history.Depth() == 0;
    uint64 scope = 0;
    if (done) {
        auto begun = history.Begin(title);
        if (begun) {
            scope = begun.Value();
        } else {
            done = Result<void>::Failure(begun.Error());
        }
    }

    if (!done) {
        copies.Clear();
        Fail(result, done.Error());
        return;
    }

    done = make(copies.View());
    if (done && select) {
        if (!owner.IsNull()) {
            (void)picked.TryPushBack(owner); // 예약했다
        }

        (void)picked.TryAppend(copies.View()); // 예약했다
        auto applied = document.Selection().Apply({SelectionMode::Replace, picked.View()});
        if (applied) {
            result.selection = applied.Value();
        } else {
            done = Result<void>::Failure(applied.Error());
        }
    }

    if (!done) {
        copies.Clear();
        Fail(result, done.Error());
        // 선택은 바뀌지 않았다. 취소하면 범위가 닫힌다.
        if (RevertRemoval(document, scope, topLevel, false, {}, result)) {
            result.revision = document.Revision();
            return;
        }
    }

    CloseScope(history, scope);
    result.revision = document.Revision();
}
#endif

// 레벨 스크립트를 바꾸기 전 검사(World::CheckSetLevelScript)가 거부한 이유다. creates면 클래스를
// 준 것이다.
CommandIssue LevelScriptIssue(ErrorCode error, bool creates) noexcept {
    return creates && error == ErrorCode::InvalidArgument ? CommandIssue::InvalidValue
                                                          : TargetLookupIssue(error);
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

// 놓은 prefab 인스턴스의 구조 편집을 막는 까닭이 있으면 거부하고 구독자에게 알린다.
bool CheckPlacedStructure(WorldDocument& document, CommandIssue issue,
                          CommandResult& result) noexcept {
    if (issue == CommandIssue::None) {
        return true;
    }

    Reject(result, issue, 0);
    document.NotifyEditRefused(issue);
    return false;
}

// actors에 든 놓은 prefab 인스턴스의 나머지 Actor를 actors와 set에 더한다. 하나를 지우면 모두
// 지우기 때문이다.
Result<void> AddWholeInstances(Allocator& allocator, World& world, Array<ObjectHandle>& actors,
                               HashSet<ObjectHandle>& set) noexcept {
    const usize chosen = actors.Size();
    HashSet<Guid> seen(allocator);
    Array<ObjectHandle> parts(allocator);
    for (usize index = 0; index < chosen; ++index) {
        const Guid key = FindPlacedPrefab(world, actors[index]).key;
        if (key == Guid{} || seen.Contains(key)) {
            continue;
        }

        if (auto added = seen.Add(key); !added) {
            return Result<void>::Failure(added.Error());
        }

        parts.Clear();
        if (auto listed = AppendPlacedActors(world, key, parts); !listed) {
            return listed;
        }

        for (const ObjectHandle part : parts) {
            auto added = set.Add(part);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (added.Value() != InsertOutcome::Inserted) {
                continue;
            }

            if (auto pushed = actors.TryPushBack(part); !pushed) {
                return pushed;
            }
        }
    }

    return Result<void>::Success();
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

    // 레벨 스크립트는 SetLevelScript만 만든다(World도 거부한다 — LevelScript 11.4절).
    auto scriptType = history.Registry().Types().IsA(type, ObjectTypeIdOf<LevelScript>());
    if (scriptType && scriptType.Value()) {
        Log::Warning(LogEditorBackend, UnspawnableLevelScriptText);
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

    if (!CheckPlacedStructure(*document, detail::PlacedComponentIssue(world, actor, type),
                              result)) {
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
        // Level의 WorldSettings와 레벨 스크립트는 지우지 않는다 — 일부만 지워지지 않게 쓰기 전에
        // 전체를 본다(41장 41.5절 2, UE CanDeleteSelectedActor).
        if (actor && !CheckDeletableActor(world, object, index, result)) {
            return result;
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

    if (auto whole = AddWholeInstances(allocator_, world, actors, actorSet); !whole) {
        Fail(result, whole.Error());
        return result;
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
        if (RevertRemoval(*document, begun.Value(), topLevel, deselected.IsOk(), previous.View(),
                          result)) {
            result.revision = document->Revision();
            return result;
        }
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

CommandResult WorldCommands::SetLevelScript(const CommandHeader& header, ObjectHandle level,
                                            const ClassRef<LevelScript>& scriptClass,
                                            bool select) noexcept {
    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    World& world = document->GetWorld();
    const ObjectHandle targets[] = {level};
    if (!CheckTargets(*document, history.Registry(), history.Access(), targets, result) ||
        !CheckStructuralEntry(*document, result)) {
        return result;
    }

    // 거부할 것은 범위를 열기 전에 모두 거부한다.
    const bool creates = scriptClass.Id() != TypeId{};
    if (auto allowed = world.CheckSetLevelScript(level, scriptClass); !allowed) {
        Reject(result, LevelScriptIssue(allowed.Error(), creates), creates ? NoTargetIndex : 0,
               allowed.Error());
        return result;
    }

    if (CheckRevision(header, *document, result)) {
        return result;
    }

    result.revision = document->Revision();
    const ObjectHandle previousScript = world.GetLevelScript(level);
    if (previousScript.IsNull() && !creates) {
        return result;
    }

    // 선택에서 뺄 옛것의 부분 트리와 앞 선택이다(DestroyObjects와 같다).
    Array<ObjectHandle> removed(allocator_);
    Array<ObjectHandle> previous(allocator_);
    Result<void> prepared = previous.TryAppend(document->Selection().Elements());
    if (prepared && !previousScript.IsNull()) {
        prepared = world.CollectSubtree(previousScript, removed);
    }

    if (!prepared) {
        Fail(result, prepared.Error());
        return result;
    }

    const bool wasSelected = previous.Contains(previousScript);
    const bool topLevel = history.Depth() == 0;
    auto begun = history.Begin(creates ? SetLevelScriptTitle : RemoveLevelScriptTitle);
    if (!begun) {
        Fail(result, begun.Error());
        return result;
    }

    auto deselected = document->Selection().Apply({SelectionMode::Remove, removed.View()});
    if (deselected) {
        result.selection = deselected.Value();
    } else {
        Fail(result, deselected.Error());
    }

    if (result.IsSuccess()) {
        auto made = SetLevelScriptRecorded(history, world, level, scriptClass);
        if (!made) {
            Fail(result, made.Error());
        } else {
            result.created = made.Value();
        }
    }

    if (!result.IsSuccess() && RevertRemoval(*document, begun.Value(), topLevel, deselected.IsOk(),
                                             previous.View(), result)) {
        result.revision = document->Revision();
        return result;
    }

    if (result.IsSuccess() && creates && (select || wasSelected)) {
        SelectCreated(*document, result.created, result);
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
        !CheckPlacedStructure(*document, detail::PlacedAttachIssue(world, child, parent), result) ||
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

#if ROCKS_WITH_EDITOR_DATA
    // 붙은 Actor는 맨 위 부모의 폴더를 따른다(46.4절 STD291 — UE ParentActors).
    if (result.IsSuccess()) {
        if (auto synced = detail::SyncAttachedActorFolder(allocator_, history, world, child,
                                                          world.GetOwningActor(parent),
                                                          ToEditOrigin(header.origin));
            !synced) {
            Fail(result, synced.Error());
        }
    }
#endif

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
        !CheckSceneComponent(world, child, 0, result) ||
        !CheckPlacedStructure(*document, detail::PlacedAttachIssue(world, child, {}), result) ||
        !CheckStructuralEntry(*document, result) || CheckRevision(header, *document, result)) {
        return result;
    }

    auto begun = history.Begin(DetachTitle);
    if (!begun) {
        Fail(result, begun.Error());
        result.revision = document->Revision();
        return result;
    }

#if ROCKS_WITH_EDITOR_DATA
    // 떼기 전의 부모다(뗀 Actor는 그 맨 위 부모의 폴더에 남는다 — UE DetachSelectedActors).
    const ObjectHandle formerParent = AttachParentActor(world, world.GetOwningActor(child));
#endif
    if (auto detached = DetachRecorded(history, world, child, rule); !detached) {
        Fail(result, detached.Error());
    }

#if ROCKS_WITH_EDITOR_DATA
    if (result.IsSuccess() && !formerParent.IsNull()) {
        if (auto synced = detail::SyncAttachedActorFolder(
                allocator_, history, world, child, formerParent, ToEditOrigin(header.origin));
            !synced) {
            Fail(result, synced.Error());
        }
    }
#endif

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

#if ROCKS_WITH_EDITOR_DATA
CommandResult WorldCommands::DuplicateActors(const CommandHeader& header,
                                             Span<const ObjectHandle> actors,
                                             const ActorDuplicateOptions& options, bool select,
                                             Array<ObjectHandle>& copies) noexcept {
    copies.Clear();
    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    World& world = document->GetWorld();
    if (!CheckTargets(*document, history.Registry(), history.Access(), actors, result,
                      PlacedTargets::Allow)) {
        return result;
    }

    for (uint32 index = 0; index < actors.Size(); ++index) {
        if (!world.HasActor(actors[index])) {
            Reject(result, CommandIssue::InvalidTarget, index);
            return result;
        }
    }

    if (!CheckStructuralEntry(*document, result) || CheckRevision(header, *document, result)) {
        return result;
    }

    RunDuplicate(*document, DuplicateActorsTitle, actors.Size(), {}, select, copies, result,
                 [&](Span<ObjectHandle> made) noexcept {
                     return DuplicateActorsRecorded(history, world, actors, options, made);
                 });
    return result;
}

CommandResult WorldCommands::MakePrefab(const CommandHeader& header, EditorAssetSession& assets,
                                        const MakePrefabRequest& request,
                                        MakePrefabFailure* failure) noexcept {
    if (failure != nullptr) {
        *failure = MakePrefabFailure{};
    }

    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    World& world = document->GetWorld();
    if (!CheckTargets(*document, history.Registry(), history.Access(), request.actors, result,
                      PlacedTargets::Allow)) {
        return result;
    }

    for (uint32 index = 0; index < request.actors.Size(); ++index) {
        if (!world.HasActor(request.actors[index])) {
            Reject(result, CommandIssue::InvalidTarget, index);
            return result;
        }
    }

    if (!CheckStructuralEntry(*document, result) || CheckRevision(header, *document, result)) {
        return result;
    }

    // 고른 목록이 선택 자체일 수 있어, 선택을 비우기 전에 베낀다.
    Array<ObjectHandle> previous(allocator_);
    Array<ObjectHandle> actors(allocator_);
    Result<void> done = previous.TryAppend(document->Selection().Elements());
    if (done) {
        done = actors.TryAppend(request.actors);
    }

    const bool topLevel = history.Depth() == 0;
    uint64 scope = 0;
    if (done) {
        auto begun = history.Begin(MakePrefabTitle);
        if (begun) {
            scope = begun.Value();
        } else {
            done = Result<void>::Failure(begun.Error());
        }
    }

    if (!done) {
        Fail(result, done.Error());
        result.revision = document->Revision();
        return result;
    }

    // 없앨 객체를 먼저 선택에서 뺀다. undo가 그 객체를 되살린 뒤에 선택을 되돌리게 된다.
    auto cleared = document->Selection().Apply({SelectionMode::Replace, {}});
    done = cleared ? Result<void>::Success() : Result<void>::Failure(cleared.Error());
    Array<ObjectHandle> placed(allocator_);
    if (done) {
        MakePrefabRequest copied = request;
        copied.actors = actors.View();
        auto made = MakePrefabFromActorsRecorded(assets, history, world, copied, failure);
        done = made ? AppendPlacedActors(world, made.Value(), placed)
                    : Result<void>::Failure(made.Error());
    }

    if (done) {
        auto picked = document->Selection().Apply({SelectionMode::Replace, placed.View()});
        if (picked) {
            result.selection = picked.Value();
            result.created = placed.IsEmpty() ? ObjectHandle{} : placed[0];
        } else {
            done = Result<void>::Failure(picked.Error());
        }
    }

    if (!done) {
        Fail(result, done.Error());
        if (RevertRemoval(*document, scope, topLevel, cleared.IsOk(), previous.View(), result)) {
            result.revision = document->Revision();
            return result;
        }
    }

    CloseScope(history, scope);
    result.revision = document->Revision();
    return result;
}

CommandResult WorldCommands::DuplicateComponents(const CommandHeader& header,
                                                 Span<const ObjectHandle> components, bool select,
                                                 Array<ObjectHandle>& copies) noexcept {
    copies.Clear();
    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    World& world = document->GetWorld();
    if (!CheckTargets(*document, history.Registry(), history.Access(), components, result)) {
        return result;
    }

    ObjectHandle owner{};
    for (uint32 index = 0; index < components.Size(); ++index) {
        ObjectHandle found{};
        if (!FindComponentOwner(world, components[index], index, found, result)) {
            return result;
        }

        if (index != 0 && found != owner) {
            Reject(result, CommandIssue::InvalidTarget, index, ErrorCode::InvalidArgument);
            return result;
        }

        owner = found;
    }

    const SettingsTargetCheck check = CheckSettingsTarget(world, owner, 0, result);
    if (check == SettingsTargetCheck::Settings) {
        Log::Warning(LogEditorBackend, NoWorldSettingsComponentsText);
    }

    if (check != SettingsTargetCheck::NotSettings) {
        return result;
    }

    if (!CheckStructuralEntry(*document, result) || CheckRevision(header, *document, result)) {
        return result;
    }

    RunDuplicate(
        *document, components.Size() > 1 ? DuplicateComponentsTitle : DuplicateComponentTitle,
        components.Size(), owner, select, copies, result, [&](Span<ObjectHandle> made) noexcept {
            return DuplicateComponentsRecorded(history, world, components, made);
        });
    if (!copies.IsEmpty()) {
        result.created = copies[0];
    }

    return result;
}

CommandResult WorldCommands::SetActorsHidden(const CommandHeader& header,
                                             Span<const ObjectHandle> actors,
                                             bool hidden) noexcept {
    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result)) {
        return result;
    }

    TransactionHistory& history = document->History();
    World& world = document->GetWorld();
    if (!CheckTargets(*document, history.Registry(), history.Access(), actors, result,
                      PlacedTargets::Allow)) {
        return result;
    }

    // 값이 바뀌는 Actor만 기록한다(기록의 앞 값은 모두 hidden의 반대다).
    Array<ObjectHandle> changing(allocator_);
    HashSet<ObjectHandle> seen(allocator_);
    if (auto reserved = seen.Reserve(actors.Size()); !reserved) {
        Fail(result, reserved.Error());
        return result;
    }

    for (uint32 index = 0; index < actors.Size(); ++index) {
        const ObjectHandle actor = actors[index];
        if (!world.HasActor(actor)) {
            Reject(result, CommandIssue::InvalidTarget, index, ErrorCode::InvalidArgument);
            return result;
        }

        if (world.IsActorTemporarilyHiddenInEditor(actor) == hidden) {
            continue;
        }

        auto added = seen.Add(actor);
        if (added && added.Value() != InsertOutcome::Inserted) {
            continue;
        }

        const Result<void> pushed =
            added ? changing.TryPushBack(actor) : Result<void>::Failure(added.Error());
        if (!pushed) {
            Fail(result, pushed.Error());
            return result;
        }
    }

    if (!CheckStructuralEntry(*document, result) || CheckRevision(header, *document, result)) {
        return result;
    }

    result.revision = document->Revision();
    if (changing.IsEmpty()) {
        return result;
    }

    auto begun = history.Begin(SetVisibilityTitle);
    if (!begun) {
        Fail(result, begun.Error());
        return result;
    }

    if (auto recorded = RecordActorsHidden(allocator_, *document, changing.View(), hidden);
        !recorded) {
        Fail(result, recorded.Error());
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}

CommandResult WorldCommands::SetCurrentFolder(const CommandHeader& header,
                                              const Guid& folder) noexcept {
    CommandResult result = StartResult(header);
    WorldDocument* document = nullptr;
    if (!CheckWorldDocument(documents_, header, document, result) ||
        !CheckStructuralEntry(*document, result) || CheckRevision(header, *document, result)) {
        return result;
    }

    result.revision = document->Revision();
    if (document->CurrentFolder() == folder) {
        return result;
    }

    TransactionHistory& history = document->History();
    auto begun = history.Begin(folder == Guid{} ? ClearCurrentFolderTitle : MakeCurrentFolderTitle);
    if (!begun) {
        Fail(result, begun.Error());
        return result;
    }

    if (auto recorded = RecordCurrentFolder(allocator_, *document, folder); !recorded) {
        Fail(result, recorded.Error());
    }

    CloseScope(history, begun.Value());
    result.revision = document->Revision();
    return result;
}
#endif

} // namespace rocks::editor
