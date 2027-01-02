#include <EditorBackend/WorldEditing/StructuralEdits.h>

#include "PlacedPrefabStructure.h"
#include "AttachRecord.h"
#include "ChildActorEdits.h"
#include "DeleteRecorded.h"
#include "PlacedPrefabRecord.h"
#include "ReservedRecord.h"
#include "RootRecord.h"
#include "StructuralEntry.h"
#include "SubtreeRecord.h"

#include <EditorBackend/EditorBackendLog.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>

namespace rocks::editor {

using detail::AppendAttached;
using detail::AttachTargetOf;
using detail::DeleteRecorded;
using detail::DeleteUnrecordedActor;
using detail::DeleteUnrecordedComponent;
using detail::EnterStructural;
using detail::PlacedAttachIssue;
using detail::PlacedComponentIssue;
using detail::PlacedEditIssue;
using detail::PromoteForComponentDelete;
using detail::ReadHierarchy;
using detail::RecordAddedComponents;
using detail::RecordSpawnedActors;
using detail::RefuseChildActorEdit;
using detail::RefusePlacedEdit;
using detail::ReservedRecord;

namespace {

// 열린 Transaction 없이 World를 바꾸는 경로의 알림이다: 범위를 벗어날 때 바꾼 것이 있었으면
// TransactionHistory::NoteUnrecorded로 알린다(기록이 없어도 문서 revision이 오르게 —
// Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.3절). 쓰기 직전에 켠다(실패해 바뀐 것이
// 없어도 알림 하나가 더 갈 뿐이다).
struct UnrecordedChange {
    explicit UnrecordedChange(TransactionHistory& owner) noexcept : history(owner) {
    }

    UnrecordedChange(const UnrecordedChange&) = delete;
    UnrecordedChange& operator=(const UnrecordedChange&) = delete;

    ~UnrecordedChange() {
        if (changed) {
            history.NoteUnrecorded();
        }
    }

    TransactionHistory& history;
    bool changed = false;
};

// child가 이 World의 파괴 대기 아닌 SceneComponent인지 본다(부착 진입점 — 아니면 그 오류).
Result<void> CheckLiveScene(World& world, ObjectHandle component) noexcept {
    auto state = world.GetComponentState(component);
    if (!state) {
        return Result<void>::Failure(state.Error());
    }

    if (state.Value() == ComponentState::PendingDestroy) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return world.With<SceneComponent>(component, [](SceneComponent&) noexcept {});
}

// 일반 하위 객체 삭제 루트 하나를 검사한다(40.13절 1): 부분 트리에 장부 형 노드가 없고 선언
// subobject가 아니며 자리가 Actor 아래다. nodes는 고쳐 쓰는 목록이다.
Result<void> CheckSubobjectRoot(World& world, ObjectHandle object,
                                Array<ObjectHandle>& nodes) noexcept {
    nodes.Clear();
    if (auto collected = world.CollectSubtree(object, nodes); !collected) {
        return collected;
    }

    for (const ObjectHandle node : nodes) {
        auto ledger = detail::IsWorldLedgerObject(world, node);
        if (!ledger) {
            return Result<void>::Failure(ledger.Error());
        }

        if (ledger.Value()) {
            Log::Warning(LogEditorBackend,
                         "Subobject #{Slot} is or contains an actor, component or level (#{Node}); "
                         "delete it with DestroyActorsRecorded or DestroyComponentsRecorded",
                         object.slot, node.slot);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    auto origin = world.Objects().GetOrigin(world.Access(), object);
    if (!origin) {
        return Result<void>::Failure(origin.Error());
    }

    if (origin.Value() == ObjectOrigin::ClassSubobject) {
        Log::Warning(LogEditorBackend,
                     "Subobject #{Slot} is declared by its owner's type; only subobjects created "
                     "on the instance can be deleted",
                     object.slot);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return detail::CheckSubobjectPlace(world, object);
}

// object의 Outer 사슬(자신 제외)에 sorted(handle 순) 원소가 있는지다 — 한 삭제 루트가 다른 루트의
// 부분 트리 안이다. Outer를 읽지 못하면 거짓이다(검사가 이미 읽었다).
bool IsNestedIn(World& world, ObjectHandle object, Span<const ObjectHandle> sorted) noexcept {
    auto outer = world.Objects().GetOuter(world.Access(), object);
    while (outer && !outer.Value().IsNull()) {
        if (algo::BinarySearch(sorted, outer.Value(), &ObjectHandleLess) != algo::NotFound) {
            return true;
        }

        outer = world.Objects().GetOuter(world.Access(), outer.Value());
    }

    return false;
}

// roots 부분 트리 밖에서 그 안을 강한 참조로 가리키는 객체가 없는지 본다(기록 없는 일반 하위 객체
// 삭제 — 40.13절 1). 있으면 Warning과 Unsupported, 찾기·할당 오류는 그 오류다.
Result<void> CheckNoOutsideReferrers(Allocator& allocator, World& world,
                                     Span<const ObjectHandle> roots) noexcept {
    Array<ObjectHandle> doomed(allocator);
    for (const ObjectHandle root : roots) {
        if (auto collected = world.CollectSubtree(root, doomed); !collected) {
            return collected;
        }
    }

    algo::Sort(doomed.View(), &ObjectHandleLess);
    Array<StrongReferrer> referrers(allocator);
    if (auto found = world.Objects().FindStrongReferrers(world.Access(), doomed.View(), referrers);
        !found) {
        return found;
    }

    for (const StrongReferrer& referrer : referrers) {
        if (algo::BinarySearch(doomed.View(), referrer.owner, &ObjectHandleLess) ==
            algo::NotFound) {
            Log::Warning(LogEditorBackend,
                         "Object #{Owner} still references a subobject to delete; delete "
                         "referenced subobjects inside a transaction so the references are cut",
                         referrer.owner.slot);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    return Result<void>::Success();
}

// Actor에 루트가 없는지다(17.11절 c3 개정 20). Actor를 빌리지 못하면 거짓이다 — 그 오류는 이어지는
// World::AddComponent가 낸다.
bool HasNoRoot(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    return root && root.Value().IsNull();
}

// component가 SceneComponent인지다(아니면 TypeMismatch로 빌리지 못한다).
bool IsSceneComponent(World& world, ObjectHandle component) noexcept {
    return world.With<SceneComponent>(component, [](SceneComponent&) noexcept {}).IsOk();
}

// Actor 루트를 root로 둔다(null이면 비운다).
Result<void> AssignRoot(World& world, ObjectHandle actor, ObjectHandle root) noexcept {
    return world.With<Actor>(
        actor, [root](Actor& value) noexcept { return value.SetRootComponent(root); });
}

// 부착 하나를 바꾼다(AttachRecorded·DetachRecorded 공통). parent는 떼기면 null이다. change가 기록에
// 항목을 더하며 바꾼다.
template <class Change>
Result<void> ChangeAttachment(TransactionHistory& history, World& world, ObjectHandle child,
                              ObjectHandle parent, Change&& change) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (auto live = CheckLiveScene(world, child); !live) {
        return live;
    }

    if (auto refused = RefuseChildActorEdit(world, child, "attached or detached"); !refused) {
        return refused;
    }

    if (auto refused = RefusePlacedEdit(PlacedAttachIssue(world, child, parent), child,
                                        "attached or detached");
        !refused) {
        return refused;
    }

    Allocator& allocator = history.GetAllocator();
    if (!entered.Value()) {
        UnrecordedChange note(history);
        note.changed = true;
        detail::AttachRecord scratch(allocator, world);
        auto changed = change(scratch);
        if (!changed) {
            return Result<void>::Failure(changed.Error());
        }

        note.changed = changed.Value();
        if (changed.Value()) {
            history.MarkStepPackages(scratch);
            // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
            if (!history.IsUnrecordedOpen()) {
                Log::Warning(LogEditorBackend,
                             "Scene component #{Slot} was re-attached outside a transaction; it "
                             "cannot be undone",
                             child.slot);
            }
        }

        return Result<void>::Success();
    }

    ReservedRecord reservation(history);
    if (auto reserved = reservation.Reserve(); !reserved) {
        return reserved;
    }

    auto made = UniquePtr<detail::AttachRecord>::TryMake(allocator, allocator, world);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    detail::AttachRecord& record = *made.Value();
    auto changed = change(record);
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    // 이미 그 상태면 기록하지 않는다(확보한 칸은 guard가 돌려놓는다).
    if (!changed.Value()) {
        return Result<void>::Success();
    }

    UniquePtr<StructuralStep> step = Move(made.Value());
    if (auto recorded = reservation.Record(step); !recorded) {
        Log::Warning(LogEditorBackend,
                     "Re-attaching scene component #{Slot} could not be recorded ({Error}); it "
                     "is put back",
                     child.slot, ErrorCodeName(recorded.Error()));
        if (auto restored = record.MoveAll(false); !restored) {
            Log::Error(LogEditorBackend,
                       "Scene component #{Slot} could not be put back ({Error}); its attachment "
                       "stays changed and cannot be undone",
                       child.slot, ErrorCodeName(restored.Error()));
        }

        // 되돌리기가 실패했을 수 있다 — 기록 없이 바뀐 것으로 알리고 패키지를 dirty로 둔다.
        history.MarkStepPackages(record);
        history.NoteUnrecorded();
        return recorded;
    }

    return Result<void>::Success();
}

// SpawnActorDeferred로 만든 actor를 준비 구간에서 prepare로 채우고 FinishSpawning까지 한다. 실패는
// Warning을 남기고 그 오류다. 그때 actor를 지우는 일은 부르는 쪽이 한다.
Result<void> PrepareSpawnedActor(TransactionHistory& history, World& world, ObjectHandle actor,
                                 const SpawnPrepare& prepare) noexcept {
    // 준비 구간 안의 기록 진입·명령은 Busy이고 값 편집은 위반으로 닫기가 Busy다(40.15절 3).
    Result<void> prepared = history.BeginSpawnPrepare();
    if (prepared) {
        prepared = prepare.function(world, actor, prepare.user);
        auto closed = history.EndSpawnPrepare();
        if (prepared && !closed) {
            prepared = Result<void>::Failure(closed.Error());
        }
    }

    if (!prepared) {
        Log::Warning(LogEditorBackend,
                     "Preparing spawned actor #{Slot} failed ({Error}); the actor is deleted",
                     actor.slot, ErrorCodeName(prepared.Error()));
        return prepared;
    }

    // FinishSpawning이 실패하면 World가 Actor를 정리 대기에 둔다 — 파괴 요청은 이미 요청됐으면
    // 성공이라 같은 정리를 한다(40.15절 4).
    prepared = world.FinishSpawning(actor);
    if (!prepared) {
        Log::Warning(LogEditorBackend,
                     "Finishing prepared spawned actor #{Slot} failed ({Error}); the actor is "
                     "deleted",
                     actor.slot, ErrorCodeName(prepared.Error()));
    }

    return prepared;
}

// Component 추가의 기록 자리를 확보한다. 루트 없는 Actor면 새 SceneComponent가 루트가
// 되므로(17.11절 c3 개정 20, UE AddNewSubobject) 그 기록 칸까지 둘이다(SceneComponent가 아니면 둘째
// 칸은 소멸자가 돌려놓는다).
Result<void> ReserveAddedComponent(ReservedRecord& reservation, ReservedRecord& rootReservation,
                                   bool rootless) noexcept {
    if (auto reserved = reservation.Reserve(); !reserved) {
        return reserved;
    }

    return rootless ? rootReservation.Reserve() : Result<void>::Success();
}

// AddComponentDeferred로 더한 component를 준비 구간에서 prepare로 채우고 등록한다. 규칙은
// PrepareSpawnedActor와 같다(40.15절 3).
Result<void> PrepareAddedComponent(TransactionHistory& history, World& world,
                                   ObjectHandle component,
                                   const ComponentPrepare& prepare) noexcept {
    Result<void> prepared = history.BeginSpawnPrepare();
    if (prepared) {
        prepared = prepare.function(world, component, prepare.user);
        auto closed = history.EndSpawnPrepare();
        if (prepared && !closed) {
            prepared = Result<void>::Failure(closed.Error());
        }
    }

    if (!prepared) {
        Log::Warning(LogEditorBackend,
                     "Preparing added component #{Slot} failed ({Error}); the component is deleted",
                     component.slot, ErrorCodeName(prepared.Error()));
        return prepared;
    }

    prepared = world.FinishAddingComponent(component);
    if (!prepared) {
        Log::Warning(LogEditorBackend,
                     "Registering prepared component #{Slot} failed ({Error}); the component is "
                     "deleted",
                     component.slot, ErrorCodeName(prepared.Error()));
    }

    return prepared;
}

// 더한 Component의 추가를 기록한다(AddComponentRecorded 두 오버로드 — 17.11절 c3). record가
// 거짓이면(열린 Transaction 없음) 기록 없이 알린다. rootless면 새 SceneComponent가 Actor의 루트가
// 된다. 기록하지 못하면 Component를 파괴 요청하고 그 오류다.
Result<ObjectHandle> RecordAddedComponent(TransactionHistory& history, World& world,
                                          ReservedRecord& reservation,
                                          ReservedRecord& rootReservation, bool record,
                                          bool rootless, ObjectHandle actor,
                                          ObjectHandle component) noexcept {
    const bool becomesRoot = rootless && IsSceneComponent(world, component);
    if (!record) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "Component #{Slot} was added outside a transaction; it cannot be undone",
                         component.slot);
        }

        const ObjectHandle addedComponent[] = {component};
        history.MarkPackages(addedComponent);
        history.NoteUnrecorded();
        if (becomesRoot) {
            if (auto assigned = AssignRoot(world, actor, component); !assigned) {
                Log::Warning(LogEditorBackend,
                             "Component #{Slot} could not become the root of its actor ({Error})",
                             component.slot, ErrorCodeName(assigned.Error()));
            }
        }

        return Result<ObjectHandle>::Success(component);
    }

    Allocator& allocator = history.GetAllocator();
    auto made = UniquePtr<detail::SubtreeRecord>::TryMake(allocator, allocator, world,
                                                          detail::SubtreeRecord::Kind::Spawn,
                                                          detail::SubtreeRecord::Roots::Component);
    Result<void> recorded =
        made ? made.Value()->AddRoot(component) : Result<void>::Failure(made.Error());
    if (recorded) {
        recorded = made.Value()->DescribePresent();
    }

    // 루트 단계는 Spawn 뒤에 둔다 — undo가 루트를 비운 뒤 Component를 없애고, redo가 되살린 뒤
    // 루트를 다시 둔다.
    UniquePtr<detail::RootRecord> rootStep;
    bool rootAssigned = false;
    if (recorded && becomesRoot) {
        auto madeRoot = UniquePtr<detail::RootRecord>::TryMake(allocator, world, actor,
                                                               ObjectHandle{}, component);
        recorded = madeRoot ? AssignRoot(world, actor, component)
                            : Result<void>::Failure(madeRoot.Error());
        rootAssigned = recorded.IsOk();
        if (madeRoot) {
            rootStep = Move(madeRoot.Value());
        }
    }

    if (recorded) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = reservation.Record(step);
    }

    if (recorded && rootStep.Get() != nullptr) {
        UniquePtr<StructuralStep> step = Move(rootStep);
        if (auto rootRecorded = rootReservation.Record(step); !rootRecorded) {
            // Spawn은 이미 기록됐다 — Component는 기록된 추가로 두고 기록 없는 루트만 비운다.
            Log::Warning(LogEditorBackend,
                         "The root of actor #{Slot} could not be recorded ({Error}); the root is "
                         "cleared",
                         actor.slot, ErrorCodeName(rootRecorded.Error()));
            if (auto cleared = AssignRoot(world, actor, ObjectHandle{}); !cleared) {
                Log::Error(LogEditorBackend,
                           "Unrecorded root of actor #{Slot} could not be cleared ({Error})",
                           actor.slot, ErrorCodeName(cleared.Error()));
                history.NoteUnrecorded();
            }
        }
    }

    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Adding component #{Slot} could not be recorded ({Error}); the component is "
                     "deleted",
                     component.slot, ErrorCodeName(recorded.Error()));
        if (rootAssigned) {
            if (auto cleared = AssignRoot(world, actor, ObjectHandle{}); !cleared) {
                Log::Error(LogEditorBackend,
                           "Unrecorded root of actor #{Slot} could not be cleared ({Error})",
                           actor.slot, ErrorCodeName(cleared.Error()));
            }
        }

        // 지우기가 실패했거나 hook이 World를 바꿨을 수 있다 — 기록 없이 바뀐 것으로 알린다(18.7절).
        DeleteUnrecordedComponent(history, world, component);
        return Result<ObjectHandle>::Failure(recorded.Error());
    }

    return Result<ObjectHandle>::Success(component);
}

} // namespace

Result<ObjectHandle> SpawnActorRecorded(TransactionHistory& history, World& world, TypeId type,
                                        const SpawnParams& params) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }
    }

    auto spawned = world.SpawnActor(type, params);
    if (!spawned) {
        return spawned;
    }

    const ObjectHandle actors[] = {spawned.Value()};
    if (auto recorded = RecordSpawnedActors(history, world, reservation, entered.Value(), actors,
                                            detail::SubtreeRecord::Roots::Actor);
        !recorded) {
        return Result<ObjectHandle>::Failure(recorded.Error());
    }

    return spawned;
}

Result<ObjectHandle> SpawnActorRecorded(TransactionHistory& history, World& world, TypeId type,
                                        const SpawnParams& params,
                                        const SpawnPrepare& prepare) noexcept {
    // prepare 없는 Spawn은 다른 오버로드다(40.15절 1 — 아무것도 바꾸지 않는다).
    if (prepare.function == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }
    }

    auto spawned = world.SpawnActorDeferred(type, params);
    if (!spawned) {
        return spawned;
    }

    const ObjectHandle actors[] = {spawned.Value()};
    Result<void> done = PrepareSpawnedActor(history, world, actors[0], prepare);
    if (done) {
        done = RecordSpawnedActors(history, world, reservation, entered.Value(), actors,
                                   detail::SubtreeRecord::Roots::Actor);
    } else {
        DeleteUnrecordedActor(history, world, actors[0]);
    }

    // 준비 구간 동안 미룬 비우기를 기록·정리를 마친 뒤 한다(40.15절 3).
    history.ResetIfRequested();
    if (!done) {
        return Result<ObjectHandle>::Failure(done.Error());
    }

    return spawned;
}

Result<void> SpawnActorsRecorded(TransactionHistory& history, World& world,
                                 Span<const ActorSpawn> spawns,
                                 Span<ObjectHandle> spawned) noexcept {
    if (spawns.IsEmpty() || spawns.Size() != spawned.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < spawns.Size(); ++index) {
        spawned[index] = ObjectHandle{};
        if (spawns[index].params == nullptr || spawns[index].prepare.function == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return reserved;
        }
    }

    usize count = 0;
    Result<void> done = Result<void>::Success();
    while (count < spawns.Size() && done) {
        const ActorSpawn& spawn = spawns[count];
        auto actor = world.SpawnActorDeferred(spawn.type, *spawn.params);
        if (!actor) {
            done = Result<void>::Failure(actor.Error());
            break;
        }

        spawned[count++] = actor.Value();
        done = PrepareSpawnedActor(history, world, actor.Value(), spawn.prepare);
    }

    if (done) {
        done = RecordSpawnedActors(history, world, reservation, entered.Value(), spawned,
                                   detail::SubtreeRecord::Roots::Actor);
    } else {
        for (usize index = 0; index < count; ++index) {
            DeleteUnrecordedActor(history, world, spawned[index]);
        }
    }

    if (!done) {
        for (ObjectHandle& actor : spawned) {
            actor = ObjectHandle{};
        }
    }

    // 준비 구간 동안 미룬 비우기를 기록·정리를 마친 뒤 한다(40.15절 3).
    history.ResetIfRequested();
    return done;
}

Result<void> DestroyActorsRecorded(TransactionHistory& history, World& world,
                                   Span<const ObjectHandle> actors) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (actors.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 회수(Collect)를 할 수 없으면(Borrow·생성 중) 지운 노드가 회수 대기로 남는다 — 쓰기 전에
    // 거부한다.
    if (auto collectable = world.Objects().CheckCollectSafepoint(world.Access()); !collectable) {
        return collectable;
    }

    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> roots(allocator);
    if (auto copied = roots.TryAppend(actors); !copied) {
        return copied;
    }

    algo::Sort(roots.View(), &ObjectHandleLess);
    for (usize index = 0; index < roots.Size(); ++index) {
        if (index > 0 && roots[index - 1] == roots[index]) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 이 World의 Actor여야 하고(아니면 그 오류) 파괴 대기가 아니어야 한다.
        auto state = world.GetActorState(roots[index]);
        if (!state) {
            return Result<void>::Failure(state.Error());
        }

        if (state.Value() == ActorState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto refused = RefuseChildActorEdit(world, roots[index], "deleted"); !refused) {
            return refused;
        }
    }

    // 인스턴스의 Actor는 인스턴스 전체를 지운다. 추적하지 않는 것은 거부한다.
    Array<ObjectHandle> plain(allocator);
    Array<detail::PlacedPrefabTarget> instances(allocator);
    if (auto split = detail::SplitPlacedActors(world, actors, "deleted", plain, instances);
        !split) {
        return split;
    }

    for (const detail::PlacedPrefabTarget& instance : instances) {
        if (PackageDirtyState state;
            history.FindPackageState(instance.level, state) && state.readOnly) {
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    if (!entered.Value()) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(
                LogEditorBackend,
                "{Count} actor(s) were deleted outside a transaction; they cannot be undone",
                actors.Size());
        }

        UnrecordedChange note(history);
        note.changed = true;
        history.MarkPackages(actors);
        // World::DestroyActor가 떼는 바깥 부모·자식(다른 Actor·Level일 수 있다)의 패키지도 둔다.
        // 인스턴스의 이웃은 RemovePlacedUnrecorded가 둔다.
        detail::MarkAttachmentNeighbors(history, world, plain.View());
        for (const ObjectHandle actor : plain) {
            if (auto destroyed = world.DestroyActor(actor); !destroyed) {
                history.RefreshAllPins();
                return destroyed;
            }
        }

        if (auto removed = detail::RemovePlacedUnrecorded(history, world, instances.View());
            !removed) {
            history.RefreshAllPins();
            return removed;
        }

        // 지운 Actor 아래 일반 하위 객체의 있음 고정을 놓는다(40.13절 3 — 자리가 없어졌다).
        history.RefreshAllPins();
        return Result<void>::Success();
    }

    return DeleteRecorded(history, world, plain.View(), detail::SubtreeRecord::Roots::Actor,
                          instances.View());
}

Result<ObjectHandle> SetLevelScriptRecorded(TransactionHistory& history, World& world,
                                            ObjectHandle level,
                                            const ClassRef<LevelScript>& scriptClass) noexcept {
    using Out = Result<ObjectHandle>;
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Out::Failure(entered.Error());
    }

    // 옛것을 지우기 전에 거부할 것을 모두 거부한다.
    if (auto allowed = world.CheckSetLevelScript(level, scriptClass); !allowed) {
        return Out::Failure(allowed.Error());
    }

    const ObjectHandle previous = world.GetLevelScript(level);
    const bool creates = scriptClass.Id() != TypeId{};
    if (previous.IsNull() && !creates) {
        return Out::Success(ObjectHandle{});
    }

    const ObjectHandle previousActor[] = {previous};
    if (!previous.IsNull() && entered.Value()) {
        // 회수할 수 없으면 지운 노드가 회수 대기로 남는다(DestroyActorsRecorded와 같다).
        if (auto collectable = world.Objects().CheckCollectSafepoint(world.Access());
            !collectable) {
            return Out::Failure(collectable.Error());
        }

        if (auto deleted = DeleteRecorded(history, world, previousActor,
                                          detail::SubtreeRecord::Roots::LevelScript);
            !deleted) {
            return Out::Failure(deleted.Error());
        }
    } else if (!previous.IsNull()) {
        history.MarkPackages(previousActor);
        detail::MarkAttachmentNeighbors(history, world, previousActor);
    }

    if (!creates && entered.Value()) {
        return Out::Success(ObjectHandle{});
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return Out::Failure(reserved.Error());
        }
    }

    auto made = world.SetLevelScript(level, scriptClass);
    if (!made) {
        if (!previous.IsNull() && !entered.Value()) {
            // 앞에서 표시한 패키지가 다음 변경의 알림에 섞이지 않게 지금 알린다.
            history.NoteUnrecorded();
        }

        return made;
    }

    if (!entered.Value()) {
        // 지운 Actor 아래 일반 하위 객체의 있음 고정을 놓는다(DestroyActorsRecorded와 같다).
        history.RefreshAllPins();
    }

    if (!creates) {
        // 기록 없이 지웠다.
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "Level script #{Slot} was removed outside a transaction; it cannot be "
                         "undone",
                         previous.slot);
        }

        history.NoteUnrecorded();
        return made;
    }

    const ObjectHandle actors[] = {made.Value()};
    if (auto recorded = RecordSpawnedActors(history, world, reservation, entered.Value(), actors,
                                            detail::SubtreeRecord::Roots::LevelScript);
        !recorded) {
        return Out::Failure(recorded.Error());
    }

    return made;
}

Result<ObjectHandle> AddComponentRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle actor, TypeId type) noexcept {
    return AddComponentRecorded(history, world, actor, type, ComponentCreateOptions{});
}

Result<ObjectHandle> AddComponentRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle actor, TypeId type,
                                          const ComponentCreateOptions& options) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    if (auto refused = RefuseChildActorEdit(world, actor, "given components"); !refused) {
        return Result<ObjectHandle>::Failure(refused.Error());
    }

    if (auto refused =
            RefusePlacedEdit(PlacedComponentIssue(world, actor, type), actor, "given components");
        !refused) {
        return Result<ObjectHandle>::Failure(refused.Error());
    }

    const bool rootless = HasNoRoot(world, actor);
    ReservedRecord reservation(history);
    ReservedRecord rootReservation(history);
    if (entered.Value()) {
        if (auto reserved = ReserveAddedComponent(reservation, rootReservation, rootless);
            !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }
    }

    auto added = world.AddComponent(actor, type, options);
    if (!added) {
        return added;
    }

    return RecordAddedComponent(history, world, reservation, rootReservation, entered.Value(),
                                rootless, actor, added.Value());
}

Result<ObjectHandle> AddComponentRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle actor, TypeId type,
                                          const ComponentPrepare& prepare) noexcept {
    // prepare 없는 추가는 다른 오버로드다(아무것도 바꾸지 않는다).
    if (prepare.function == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    if (auto refused = RefuseChildActorEdit(world, actor, "given components"); !refused) {
        return Result<ObjectHandle>::Failure(refused.Error());
    }

    if (auto refused =
            RefusePlacedEdit(PlacedComponentIssue(world, actor, type), actor, "given components");
        !refused) {
        return Result<ObjectHandle>::Failure(refused.Error());
    }

    const bool rootless = HasNoRoot(world, actor);
    ReservedRecord reservation(history);
    ReservedRecord rootReservation(history);
    if (entered.Value()) {
        if (auto reserved = ReserveAddedComponent(reservation, rootReservation, rootless);
            !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }
    }

    auto added = world.AddComponentDeferred(actor, type);
    if (!added) {
        return added;
    }

    const ObjectHandle component = added.Value();
    Result<ObjectHandle> finished = Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    if (auto prepared = PrepareAddedComponent(history, world, component, prepare); prepared) {
        finished = RecordAddedComponent(history, world, reservation, rootReservation,
                                        entered.Value(), rootless, actor, component);
    } else {
        DeleteUnrecordedComponent(history, world, component);
        finished = Result<ObjectHandle>::Failure(prepared.Error());
    }

    // 준비 구간 동안 미룬 비우기를 기록·정리를 마친 뒤 한다(40.15절 3).
    history.ResetIfRequested();
    return finished;
}

Result<void> AddComponentsRecorded(TransactionHistory& history, World& world,
                                   Span<const ComponentAdd> adds,
                                   Span<ObjectHandle> added) noexcept {
    if (adds.IsEmpty() || adds.Size() != added.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < adds.Size(); ++index) {
        added[index] = ObjectHandle{};
        if (adds[index].prepare.function == nullptr) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    for (const ComponentAdd& add : adds) {
        if (auto refused = RefuseChildActorEdit(world, add.actor, "given components"); !refused) {
            return refused;
        }

        if (auto refused = RefusePlacedEdit(PlacedComponentIssue(world, add.actor, add.type),
                                            add.actor, "given components");
            !refused) {
            return refused;
        }

        if (HasNoRoot(world, add.actor)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return reserved;
        }
    }

    usize count = 0;
    Result<void> done = Result<void>::Success();
    while (count < adds.Size() && done) {
        const ComponentAdd& add = adds[count];
        auto component = world.AddComponentDeferred(add.actor, add.type);
        if (!component) {
            done = Result<void>::Failure(component.Error());
            break;
        }

        added[count++] = component.Value();
        done = PrepareAddedComponent(history, world, component.Value(), add.prepare);
    }

    // prepare가 서로 붙였으면 redo가 모두 되살린 뒤 다시 붙인다(62장 62.4절).
    Array<ObjectHandle> attached(history.GetAllocator());
    if (done) {
        done = AppendAttached(world, added, attached);
    }

    if (done) {
        done = RecordAddedComponents(history, world, reservation, entered.Value(), added,
                                     attached.View());
    } else {
        for (usize index = 0; index < count; ++index) {
            DeleteUnrecordedComponent(history, world, added[index]);
        }
    }

    if (!done) {
        for (ObjectHandle& component : added) {
            component = ObjectHandle{};
        }
    }

    // 준비 구간 동안 미룬 비우기를 기록·정리를 마친 뒤 한다(40.15절 3).
    history.ResetIfRequested();
    return done;
}

Result<void> DestroyComponentsRecorded(TransactionHistory& history, World& world,
                                       Span<const ObjectHandle> components) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (components.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto collectable = world.Objects().CheckCollectSafepoint(world.Access()); !collectable) {
        return collectable;
    }

    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> sorted(allocator);
    if (auto copied = sorted.TryAppend(components); !copied) {
        return copied;
    }

    for (const ObjectHandle component : components) {
        if (auto refused = RefuseChildActorEdit(world, component, "deleted"); !refused) {
            return refused;
        }

        if (auto refused =
                RefusePlacedEdit(PlacedEditIssue(world, component), component, "deleted");
            !refused) {
            return refused;
        }
    }

    algo::Sort(sorted.View(), &ObjectHandleLess);
    for (usize index = 0; index < sorted.Size(); ++index) {
        const ObjectHandle component = sorted[index];
        if (index > 0 && sorted[index - 1] == component) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 이 World의 Component여야 하고(아니면 그 오류) 파괴 대기(소유 Actor 포함)가 아니어야 한다.
        auto state = world.GetComponentState(component);
        if (!state) {
            return Result<void>::Failure(state.Error());
        }

        if (state.Value() == ComponentState::PendingDestroy) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 선언 subobject와 루트는 지우지 않는다(UE도 Instance Component만 — 되살리기가
        // subobject 필드·rootComponent를 되돌리지 않는다, 17.11절 c3).
        auto origin = world.Objects().GetOrigin(world.Access(), component);
        if (!origin) {
            return Result<void>::Failure(origin.Error());
        }

        auto owner = world.With<Component>(
            component, [](Component& value) noexcept { return value.GetOwner(); });
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        auto rootComponent = world.With<Actor>(
            owner.Value(), [](Actor& value) noexcept { return value.RootComponent(); });
        if (!rootComponent) {
            return Result<void>::Failure(rootComponent.Error());
        }

        if (origin.Value() == ObjectOrigin::ClassSubobject || rootComponent.Value() == component) {
            Log::Warning(LogEditorBackend,
                         "Component #{Slot} is the root or a class-declared component of its "
                         "actor; only components added to the instance can be deleted",
                         component.slot);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    if (!entered.Value()) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "{Count} component(s) were deleted outside a transaction; they cannot be "
                         "undone",
                         components.Size());
        }

        UnrecordedChange note(history);
        note.changed = true;
        history.MarkPackages(components);
        detail::AttachRecord scratch(allocator, world);
        const Result<void> promoted =
            PromoteForComponentDelete(world, components, scratch, allocator);
        // 승격한 자식·부모(다른 Actor·Level일 수 있다)의 패키지를 둔다(실패해도 바뀐 것까지).
        history.MarkStepPackages(scratch);
        if (!promoted) {
            return Result<void>::Failure(promoted.Error());
        }

        for (const ObjectHandle component : components) {
            if (auto destroyed = world.DestroyComponent(component); !destroyed) {
                history.RefreshAllPins();
                return destroyed;
            }
        }

        // 지운 Component 아래 일반 하위 객체의 있음 고정을 놓는다(40.13절 3).
        history.RefreshAllPins();
        return Result<void>::Success();
    }

    return DeleteRecorded(history, world, components, detail::SubtreeRecord::Roots::Component);
}

Result<ObjectHandle> NewSubobjectRecorded(TransactionHistory& history, World& world,
                                          ObjectHandle outer, TypeId type,
                                          StringView name) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<ObjectHandle>::Failure(entered.Error());
    }

    if (name.IsEmpty()) {
        return Result<ObjectHandle>::Failure(ErrorCode::InvalidArgument);
    }

    // 장부 형은 World API로만 만든다(40.13절 1 — 장부 밖에서 만들면 World가 모른다).
    auto ledger = detail::IsWorldLedgerType(world, type);
    if (!ledger) {
        return Result<ObjectHandle>::Failure(ledger.Error());
    }

    if (ledger.Value()) {
        Log::Warning(LogEditorBackend,
                     "A subobject cannot be an actor, component or level; create it with "
                     "SpawnActorRecorded or AddComponentRecorded");
        return Result<ObjectHandle>::Failure(ErrorCode::Unsupported);
    }

    if (auto placed = detail::CheckSubobjectPlace(world, outer); !placed) {
        return Result<ObjectHandle>::Failure(placed.Error());
    }

    if (auto refused = RefuseChildActorEdit(world, outer, "given subobjects"); !refused) {
        return Result<ObjectHandle>::Failure(refused.Error());
    }

    if (auto refused = RefusePlacedEdit(PlacedEditIssue(world, outer), outer, "given subobjects");
        !refused) {
        return Result<ObjectHandle>::Failure(refused.Error());
    }

    ReservedRecord reservation(history);
    if (entered.Value()) {
        if (auto reserved = reservation.Reserve(); !reserved) {
            return Result<ObjectHandle>::Failure(reserved.Error());
        }
    }

    // 만든 객체는 기록이 있음 고정으로 쥘 때까지 이 RootRef가 살린다. 형이 선언한 subobject도 같은
    // 생성 트랜잭션에서 만든다(UE NewObject가 생성자에서 CreateDefaultSubobject를 부르는 것과 같다
    // — SpawnActor·graph 복원과 같은 경로).
    RootRef<Object> created;
    {
        ObjectAccessScope scope(world.Access());
        ConstructionContext construction(world.Objects(), world.Access());
        auto made = construction.Create<Object>(type, outer, name);
        if (!made) {
            return Result<ObjectHandle>::Failure(made.Error());
        }

        ObjectHandle parts[MaxClassSubobjects];
        if (auto declared = construction.CreateDeclaredSubobjects(made.Value(), parts); !declared) {
            return Result<ObjectHandle>::Failure(declared.Error());
        }

        auto committed = construction.Commit();
        if (!committed) {
            return Result<ObjectHandle>::Failure(committed.Error());
        }

        created = Move(committed.Value());
    }

    const ObjectHandle object = created.Handle();
    const ObjectHandle createdObject[] = {object};
    if (!entered.Value()) {
        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "Subobject #{Slot} was created outside a transaction; it cannot be undone",
                         object.slot);
        }

        history.MarkPackages(createdObject);
        history.NoteUnrecorded();
        return Result<ObjectHandle>::Success(object);
    }

    Allocator& allocator = history.GetAllocator();
    auto made = UniquePtr<detail::SubtreeRecord>::TryMake(allocator, allocator, world,
                                                          detail::SubtreeRecord::Kind::Spawn,
                                                          detail::SubtreeRecord::Roots::Subobject);
    Result<void> recorded =
        made ? made.Value()->AddRoot(object) : Result<void>::Failure(made.Error());
    if (recorded) {
        // 있음 고정을 쥔다(Describe — 40.13절 3).
        recorded = made.Value()->DescribePresent();
    }

    // 확보한 기록도 그 사이 hook이 Transaction을 닫았으면 실패한다(17.11절 c2 재검토) — 만든 객체를
    // 버린다.
    if (recorded) {
        UniquePtr<StructuralStep> step = Move(made.Value());
        recorded = reservation.Record(step);
    }

    if (!recorded) {
        Log::Warning(LogEditorBackend,
                     "Creating subobject #{Slot} could not be recorded ({Error}); the subobject is "
                     "discarded",
                     object.slot, ErrorCodeName(recorded.Error()));
        history.MarkPackages(createdObject);
        if (auto discarded = world.Objects().Discard(world.Access(), object); !discarded) {
            Log::Error(LogEditorBackend,
                       "Unrecorded subobject #{Slot} could not be discarded ({Error}); it stays "
                       "and cannot be undone",
                       object.slot, ErrorCodeName(discarded.Error()));
        }

        history.NoteUnrecorded();
        return Result<ObjectHandle>::Failure(recorded.Error());
    }

    return Result<ObjectHandle>::Success(object);
}

Result<void> DestroySubobjectsRecorded(TransactionHistory& history, World& world,
                                       Span<const ObjectHandle> objects) noexcept {
    auto entered = EnterStructural(history, world);
    if (!entered) {
        return Result<void>::Failure(entered.Error());
    }

    if (objects.IsEmpty()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto collectable = world.Objects().CheckCollectSafepoint(world.Access()); !collectable) {
        return collectable;
    }

    Allocator& allocator = history.GetAllocator();
    Array<ObjectHandle> sorted(allocator);
    if (auto copied = sorted.TryAppend(objects); !copied) {
        return copied;
    }

    algo::Sort(sorted.View(), &ObjectHandleLess);
    Array<ObjectHandle> nodes(allocator);
    for (usize index = 0; index < sorted.Size(); ++index) {
        if (index > 0 && sorted[index - 1] == sorted[index]) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (auto checked = CheckSubobjectRoot(world, sorted[index], nodes); !checked) {
            return checked;
        }
    }

    for (const ObjectHandle object : objects) {
        if (auto refused = RefuseChildActorEdit(world, object, "deleted"); !refused) {
            return refused;
        }

        if (auto refused = RefusePlacedEdit(PlacedEditIssue(world, object), object, "deleted");
            !refused) {
            return refused;
        }
    }

    // 한 루트가 다른 루트 안이면 그 루트의 스냅샷이 이미 담는다 — 호출자 목록 오류다.
    for (const ObjectHandle object : sorted) {
        if (IsNestedIn(world, object, sorted.View())) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    if (!entered.Value()) {
        // 기록 없는 삭제는 바깥 참조를 끊을 기록이 없다 — 남기면 Discard된 handle을 가리키게 되므로
        // 받지 않는다(40.13절 1).
        if (auto outside = CheckNoOutsideReferrers(allocator, world, sorted.View()); !outside) {
            return outside;
        }

        // 기록 없는 편집 구간 안이면 알리지 않는다(40장 40.17절 2).
        if (!history.IsUnrecordedOpen()) {
            Log::Warning(LogEditorBackend,
                         "{Count} subobject(s) were deleted outside a transaction; they cannot be "
                         "undone",
                         objects.Size());
        }

        UnrecordedChange note(history);
        note.changed = true;
        history.MarkPackages(objects);
        usize discardedCount = 0;
        for (const ObjectHandle object : objects) {
            if (auto discarded = world.Objects().Discard(world.Access(), object); !discarded) {
                Log::Error(LogEditorBackend,
                           "Subobject #{Slot} could not be deleted ({Error}); {Count} of {Total} "
                           "were deleted",
                           object.slot, ErrorCodeName(discarded.Error()), discardedCount,
                           objects.Size());
                history.RefreshAllPins();
                return discarded;
            }

            ++discardedCount;
        }

        // 생성 기록의 있음 고정이 지운 루트를 쥐고 있으면 놓는다(40.13절 3).
        history.RefreshAllPins();
        return Result<void>::Success();
    }

    return DeleteRecorded(history, world, objects, detail::SubtreeRecord::Roots::Subobject);
}

Result<void> AttachRecorded(TransactionHistory& history, World& world, ObjectHandle child,
                            ObjectHandle parent, const AttachmentRules& rules,
                            StringView socket) noexcept {
    if (auto live = CheckLiveScene(world, parent); !live) {
        return live;
    }

    // 자식 Actor는 다시 만들 때마다 새 객체라 거기 붙인 것을 저장할 수 없다. 자식을 만든 컴포넌트에
    // 붙인다. 그 컴포넌트에는 자식의 socket이 없다.
    const ObjectHandle target = AttachTargetOf(world, parent);
    const StringView targetSocket = target == parent ? socket : StringView();
    return ChangeAttachment(history, world, child, target,
                            [&](detail::AttachRecord& record) noexcept {
                                return record.Attach(child, target, rules, targetSocket);
                            });
}

Result<void> DetachRecorded(TransactionHistory& history, World& world, ObjectHandle child,
                            AttachmentRule rule) noexcept {
    return ChangeAttachment(history, world, child, {}, [&](detail::AttachRecord& record) noexcept {
        return record.Detach(child, rule);
    });
}

} // namespace rocks::editor
