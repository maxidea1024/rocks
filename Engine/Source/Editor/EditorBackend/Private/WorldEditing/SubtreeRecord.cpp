#include <Base/Compiler.h>

#include "SubtreeRecord.h"

#include "ImportExternals.h"
#include "StructuralGraphLimits.h"

#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <Object/NativeEditData.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/TypeLease.h>
#include <Object/TypeRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Fatal.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/Component.generated.h>
#include <World/Component.h>
#include <World/Level.generated.h>
#include <World/Level.h>
#include <World/SceneComponent.generated.h>
#include <World/SceneComponent.h>
#include <World/World.h>

namespace rocks::editor::detail {

namespace {

// 회수가 끝나 붙잡힌 노드인지다(아니면 회수 대기 — 외부 Borrow 등).
bool IsReclaimed(World& world, ObjectHandle node) noexcept {
    auto state = world.Objects().InspectLifecycle(world.Access(), node);
    return state && state.Value() == ObjectLifecycle::Retired;
}

// 되살리는 항목 하나의 native 편집 데이터 읽기 문맥이다(WorldRestoreLoaded user).
struct SubtreeNativeRestore {
    World& world;
    Span<const ObjectHandle> nodes;
    Span<const uint8> data;
    // 읽기 실패의 오류다(None이면 성공이거나 콜백이 불리지 않았다 — 되살리기 실패).
    ErrorCode error = ErrorCode::None;
};

// 로드 뒤·등록 전 콜백이다(40.6절 3 — 노드는 이미 스냅샷 handle로 로드됐다).
void ReadSubtreeNativeData(void* user) noexcept {
    SubtreeNativeRestore& native = *static_cast<SubtreeNativeRestore*>(user);
    if (auto read = ApplyNativeEditData(native.world.Objects(), native.world.Access(), native.nodes,
                                        native.data);
        !read) {
        native.error = read.Error();
    }
}

// hold에 handle이 등록돼 있는지다(되살린 루트가 그 슬롯인지 — 새 handle로 조용히 만들지 않는다).
bool SubtreeHoldHas(const ObjectSlotHold& hold, ObjectHandle handle) noexcept {
    for (usize position = 0; position < hold.Size(); ++position) {
        if (hold.HandleAt(position) == handle) {
            return true;
        }
    }

    return false;
}

} // namespace

void CollectNow(World& world, const char* what) noexcept {
    ObjectRegistry& objects = world.Objects();
    const GcPhase phase = objects.CollectionPhase();
    Result<void> closed = Result<void>::Success();
    if (phase == GcPhase::Marking) {
        closed = objects.CancelCollection(world.Access());
    } else if (phase != GcPhase::Idle) {
        closed = objects.FinishCollectionDeferringReclaim(world.Access());
    }

    if (!closed) {
        Log::Warning(LogEditorBackend,
                     "{What} could not close the running incremental collection ({Error})", what,
                     ErrorCodeName(closed.Error()));
        return;
    }

    if (auto collected = objects.Collect(world.Access()); !collected) {
        Log::Warning(LogEditorBackend, "{What} could not collect the deleted objects ({Error})",
                     what, ErrorCodeName(collected.Error()));
    }
}

Result<bool> IsWorldLedgerType(World& world, TypeId type) noexcept {
    TypeRegistry& types = world.Objects().Types();
    const TypeId ledger[] = {ObjectTypeIdOf<Actor>(), ObjectTypeIdOf<Component>(),
                             ObjectTypeIdOf<Level>()};
    for (const TypeId base : ledger) {
        auto derived = types.IsA(type, base);
        if (!derived) {
            return derived;
        }

        if (derived.Value()) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<bool> IsWorldLedgerObject(World& world, ObjectHandle object) noexcept {
    auto lease = world.Objects().AcquireType(world.Access(), object);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    return Result<bool>::Success(lease.Value().IsA(ObjectTypeIdOf<Actor>()) ||
                                 lease.Value().IsA(ObjectTypeIdOf<Component>()) ||
                                 lease.Value().IsA(ObjectTypeIdOf<Level>()));
}

Result<void> CheckSubobjectPlace(World& world, ObjectHandle start) noexcept {
    ObjectRegistry& objects = world.Objects();
    ObjectHandle current = start;
    while (!current.IsNull()) {
        auto state = objects.InspectLifecycle(world.Access(), current);
        if (!state) {
            return Result<void>::Failure(state.Error());
        }

        if (state.Value() != ObjectLifecycle::Alive) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (world.HasActor(current)) {
            auto actorState = world.GetActorState(current);
            if (!actorState) {
                return Result<void>::Failure(actorState.Error());
            }

            return actorState.Value() == ActorState::PendingDestroy
                       ? Result<void>::Failure(ErrorCode::InvalidArgument)
                       : Result<void>::Success();
        }

        auto lease = objects.AcquireType(world.Access(), current);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        // 파괴 대기 Component는 lifecycle이 아직 Alive다 — World 상태로 본다.
        if (lease.Value().IsA(ObjectTypeIdOf<Component>())) {
            auto componentState = world.GetComponentState(current);
            if (!componentState) {
                return Result<void>::Failure(componentState.Error());
            }

            if (componentState.Value() == ComponentState::PendingDestroy) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        auto outer = objects.GetOuter(world.Access(), current);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        current = outer.Value();
    }

    return Result<void>::Failure(ErrorCode::InvalidArgument);
}

SubtreeRecord::SubtreeRecord(Allocator& allocator, World& world, Kind kind, Roots roots) noexcept
    : allocator_(allocator), world_(world), kind_(kind), roots_(roots), attach_(allocator, world),
      links_(allocator, world), entries_(allocator), objects_(allocator), covered_(allocator) {
}

StringView SubtreeRecord::RootNoun() const noexcept {
    switch (roots_) {
    case Roots::Actor:
        return "Actor";
    case Roots::LevelScript:
        return "Level script";
    case Roots::Component:
        return "Component";
    case Roots::Subobject:
        return "Subobject";
    }

    platform::Fatal("A structural record has an unknown root kind");
}

Result<void> SubtreeRecord::AddRoot(ObjectHandle root) noexcept {
    auto made = UniquePtr<SubtreeEntry>::TryMake(allocator_, allocator_);
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    made.Value()->root = root;
    return entries_.TryPushBack(Move(made.Value()));
}

Result<void> SubtreeRecord::DescribePresent() noexcept {
    return DescribeEntries(DescribeMode::Final);
}

Result<void> SubtreeRecord::DescribeEntries(DescribeMode mode) noexcept {
    if (!AnyPresent()) {
        return Result<void>::Success();
    }

    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        if (!entry->present || entry->lost) {
            continue;
        }

        if (auto described = Describe(*entry, mode); !described) {
            return described;
        }
    }

    return RebuildObjects();
}

bool SubtreeRecord::IsRootLive(const SubtreeEntry& entry) const noexcept {
    // 파괴 요청만 되고 아직 정리되지 않은 루트는 lifecycle이 Alive라 World 상태도 본다(c2 재검토
    // 하 4).
    // 일반 하위 객체는 장부가 없다 — 루트부터 Actor까지의 자리를 본다(40.13절 2).
    auto state = world_.Objects().InspectLifecycle(world_.Access(), entry.root);
    bool pending = false;
    switch (roots_) {
    case Roots::Actor:
    case Roots::LevelScript: {
        auto actorState = world_.GetActorState(entry.root);
        pending = !actorState || actorState.Value() == ActorState::PendingDestroy;
        break;
    }
    case Roots::Component: {
        auto componentState = world_.GetComponentState(entry.root);
        pending = !componentState || componentState.Value() == ComponentState::PendingDestroy;
        break;
    }
    case Roots::Subobject:
        pending = !CheckSubobjectPlace(world_, entry.root);
        break;
    }

    return state && state.Value() == ObjectLifecycle::Alive && !pending;
}

Result<void> SubtreeRecord::Describe(SubtreeEntry& entry, DescribeMode mode) noexcept {
    entry.nodes.Clear();
    // 기록 밖(관찰자·스크립트의 직접 파괴)에서 없어진 루트는 이 기록이 다룰 수 없다 — 그 항목만
    // 건너뛴다(나머지 항목의 적용을 막지 않는다).
    if (!IsRootLive(entry)) {
        // 준비 때는 같은 Transaction의 앞 단계가 아직 되살리지 않았을 수 있다(만들고 지운 한
        // Transaction의 undo — 삭제 기록이 먼저 되살린다). 쓰기 직전에 다시 본다.
        if (mode == DescribeMode::Final) {
            Log::Warning(LogEditorBackend,
                         "{Kind} #{Slot} was destroyed outside the transaction history; its "
                         "recorded change is skipped",
                         RootNoun(), entry.root.slot);
            entry.lost = true;
        }

        return SyncPresentPin(entry);
    }

    if (auto collected = world_.CollectSubtree(entry.root, entry.nodes); !collected) {
        return collected;
    }

    const ObjectHandle root = entry.root;
    if (roots_ == Roots::Subobject) {
        auto outer = world_.Objects().GetOuter(world_.Access(), root);
        if (!outer) {
            return Result<void>::Failure(outer.Error());
        }

        entry.owner = outer.Value();
        entry.position = 0;
        return SyncPresentPin(entry);
    }

    bool listed = false;
    usize position = 0;
    const auto find = [&](Span<const ObjectHandle> list) noexcept {
        for (usize index = 0; index < list.Size() && !listed; ++index) {
            listed = list[index] == root;
            position = index;
        }
    };
    if (HasActorRoots()) {
        auto level = world_.GetActorLevel(root);
        if (!level) {
            return Result<void>::Failure(level.Error());
        }

        entry.owner = level.Value();
        auto found =
            world_.With<Level>(entry.owner, [&](Level& value) noexcept { find(value.Actors()); });
        if (!found) {
            return Result<void>::Failure(found.Error());
        }
    } else {
        auto owner = world_.With<Component>(
            root, [](Component& value) noexcept { return value.GetOwner(); });
        if (!owner) {
            return Result<void>::Failure(owner.Error());
        }

        entry.owner = owner.Value();
        auto found = world_.With<Actor>(entry.owner,
                                        [&](Actor& value) noexcept { find(value.Components()); });
        if (!found) {
            return Result<void>::Failure(found.Error());
        }
    }

    // owner 목록에 없으면 World 장부가 어긋났다(계약 위반).
    if (!listed) {
        platform::Fatal("A structural record root is missing from the list of its own owner");
    }

    entry.position = static_cast<uint32>(position);
    return Result<void>::Success();
}

void SubtreeRecord::DropSnapshot(SubtreeEntry& entry) noexcept {
    entry.snapshot.Empty();
    entry.nativeData.Empty();
    entry.imports.Empty();
    entry.strongImports.Empty();
    entry.pins.Empty();
    entry.orders.Empty();
    entry.orderedChildren.Empty();
    entry.hiddenInEditor = false;
}

Result<void> SubtreeRecord::CaptureOrders(SubtreeEntry& entry) noexcept {
    entry.orders.Clear();
    entry.orderedChildren.Clear();
    // 일반 하위 객체 부분 트리에는 장부 형(SceneComponent)이 없다(진입점이 거부한다).
    if (roots_ == Roots::Subobject) {
        return Result<void>::Success();
    }

    for (const ObjectHandle node : entry.nodes) {
        // SceneComponent가 아닌 노드(Actor·일반 Component)는 TypeMismatch로 건너뛴다.
        auto captured = world_.With<SceneComponent>(node, [&](SceneComponent& scene) noexcept {
            const Span<const ObjectHandle> children = scene.Children();
            if (children.Size() < 2) {
                return Result<void>::Success();
            }

            if (auto room = entry.orders.TryReserve(entry.orders.Size() + 1); !room) {
                return room;
            }

            ChildOrder order;
            order.parent = node;
            order.start = static_cast<uint32>(entry.orderedChildren.Size());
            order.count = static_cast<uint32>(children.Size());
            if (auto appended = entry.orderedChildren.TryAppend(children); !appended) {
                return appended;
            }

            (void)entry.orders.TryPushBack(order);
            return Result<void>::Success();
        });
        if (!captured && captured.Error() != ErrorCode::TypeMismatch) {
            return captured;
        }
    }

    return Result<void>::Success();
}

void SubtreeRecord::RestoreOrders(const SubtreeEntry& entry) noexcept {
    for (const ChildOrder& order : entry.orders) {
        for (uint32 index = 0; index < order.count; ++index) {
            const ObjectHandle child = entry.orderedChildren[order.start + index];
            auto placed = world_.With<SceneComponent>(
                order.parent, [child, index](SceneComponent& scene) noexcept {
                    return scene.ReorderChild(child, index);
                });
            if (!placed) {
                Log::Warning(LogEditorBackend,
                             "The order of the children of scene component #{Slot} could not be "
                             "restored ({Error})",
                             order.parent.slot, ErrorCodeName(placed.Error()));
                break;
            }
        }
    }
}

Result<void> SubtreeRecord::Snapshot(SubtreeEntry& entry) noexcept {
    ImportAllExternals hooks;
    ObjectGraphSaveOptions options;
    options.limits = MakeStructuralGraphLimits();
    options.externals = GraphExternalPolicy::Admit;
    options.weakExternals = GraphWeakExternalPolicy::Import;
    options.writeNodeTable = true;
    options.unsaveable = UnsaveablePolicy::Keep;
    options.hooks = &hooks;
    auto saved = SaveObjectGraphSet(allocator_, world_.Objects(), world_.Access(),
                                    entry.nodes.View(), options);
    if (!saved) {
        return Result<void>::Failure(saved.Error());
    }

    entry.imports.Clear();
    if (auto reserved = entry.imports.TryReserve(saved.Value().Externals().Size()); !reserved) {
        return reserved;
    }

    for (const GraphExternal& external : saved.Value().Externals()) {
        (void)entry.imports.TryPushBack(external.target);
    }

    if (auto captured = CaptureOrders(entry); !captured) {
        return captured;
    }

    // 리플렉션 밖 데이터는 형 hook 짝이 직접 쓴다(40장 40.6절 3 — 실패는 스냅샷 실패).
    entry.nativeData.Clear();
    if (auto appended = AppendNativeEditData(world_.Objects(), world_.Access(), entry.nodes.View(),
                                             entry.nativeData);
        !appended) {
        return appended;
    }

#if ROCKS_WITH_EDITOR_DATA
    entry.hiddenInEditor = HasActorRoots() && world_.IsActorTemporarilyHiddenInEditor(entry.root);
#endif

    PinImports(entry, saved.Value().Externals());
    entry.snapshot = saved.Value().TakeBytes();
    return Result<void>::Success();
}

void SubtreeRecord::PinImports(SubtreeEntry& entry, Span<const GraphExternal> externals) noexcept {
    // 바깥 대상이 지운 부분 트리만의 강한 참조로 살던 객체여도 "없음" 동안 회수되지 않게 쥔다(UE
    // FTransaction::AddReferencedObjects — 17.11절 c2 리뷰). 약한 import는 쥐지 않는다.
    entry.pins.Clear();
    entry.strongImports.Clear();
    usize strong = 0;
    for (const GraphExternal& external : externals) {
        strong += external.weakOnly ? 0 : 1;
    }

    usize failed = 0;
    ErrorCode firstError = ErrorCode::None;
    Result<void> reserved = entry.pins.TryReserve(strong);
    if (reserved) {
        reserved = entry.strongImports.TryReserve(strong);
    }

    if (!reserved) {
        failed = strong;
        firstError = reserved.Error();
    }

    for (usize index = 0; failed == 0 && index < externals.Size(); ++index) {
        if (externals[index].weakOnly) {
            continue;
        }

        (void)entry.strongImports.TryPushBack(externals[index].target);
        auto pin = world_.Objects().TryPin<Object>(world_.Access(), externals[index].target);
        if (!pin) {
            ++failed;
            firstError = firstError == ErrorCode::None ? pin.Error() : firstError;
            continue;
        }

        (void)entry.pins.TryPushBack(Move(pin.Value()));
    }

    if (failed != 0) {
        Log::Warning(LogEditorBackend,
                     "{Count} object(s) referenced by deleted {Kind} #{Slot} could not be kept "
                     "alive ({Error}); restoring it may fail",
                     failed, RootNoun(), entry.root.slot, ErrorCodeName(firstError));
    }
}

Result<void> SubtreeRecord::RebuildObjects() noexcept {
    usize total = 0;
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        total += entry->nodes.Size();
    }

    // 새 배열에 만든 뒤 맞바꾼다 — 할당이 실패하면 옛 덮개가 남아 고정 제외가 사라지지 않는다.
    Array<ObjectHandle> objects(allocator_);
    Array<ObjectHandle> covered(allocator_);
    Result<void> reserved = objects.TryReserve(total);
    if (reserved) {
        reserved = covered.TryReserve(total);
    }

    if (!reserved) {
        return reserved;
    }

    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        (void)objects.TryAppend(entry->nodes.View());
    }

    (void)covered.TryAppend(objects.View());
    algo::Sort(covered.View(), &ObjectHandleLess);
    objects_ = Move(objects);
    covered_ = Move(covered);
    return Result<void>::Success();
}

Result<void> SubtreeRecord::CollectRootNodes(Array<RootNode>& out) const noexcept {
    out.Clear();
    for (usize index = 0; index < entries_.Size(); ++index) {
        const SubtreeEntry& entry = *entries_[index];
        if (!entry.present || entry.lost) {
            continue;
        }

        if (auto reserved = out.TryReserve(out.Size() + entry.nodes.Size()); !reserved) {
            return reserved;
        }

        for (const ObjectHandle node : entry.nodes) {
            (void)out.TryPushBack(RootNode{node, static_cast<uint32>(index)}); // 예약했다
        }
    }

    algo::Sort(out.View(), [](const RootNode& left, const RootNode& right) noexcept {
        return ObjectHandleLess(left.handle, right.handle);
    });
    return Result<void>::Success();
}

Result<void> SubtreeRecord::CheckRootLinks() noexcept {
    if (entries_.Size() < 2) {
        return Result<void>::Success();
    }

    Array<RootNode> nodes(allocator_);
    if (auto collected = CollectRootNodes(nodes); !collected) {
        return collected;
    }

    return RootLinks::Check(allocator_, world_, nodes.View());
}

void SubtreeRecord::CutRootLinks() noexcept {
    if (kind_ != Kind::Spawn || entries_.Size() < 2) {
        return;
    }

    Array<RootNode> nodes(allocator_);
    Result<void> cut = CollectRootNodes(nodes);
    bool linked = false;
    for (usize index = 0; cut && index < entries_.Size(); ++index) {
        const SubtreeEntry& entry = *entries_[index];
        for (const ObjectHandle target : entry.strongImports) {
            const uint32 root = RootOf(nodes.View(), target);
            linked = linked || (entry.present && !entry.lost && root != OutsideRoots &&
                                root != static_cast<uint32>(index));
        }
    }

    if (cut && !linked) {
        return;
    }

    if (cut) {
        cut = links_.Cut(nodes.View());
    }

    // 끊은 값으로 다시 찍는다(강한 import와 고정이 바뀐다).
    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        if (cut && entry->present && !entry->lost) {
            cut = Snapshot(*entry);
        }
    }

    if (!cut) {
        Log::Warning(LogEditorBackend,
                     "References between {Count} actors created together could not be cut "
                     "({Error}); redo may not restore them",
                     entries_.Size(), ErrorCodeName(cut.Error()));
    }
}

Result<void> SubtreeRecord::Detach() noexcept {
    // 부착을 먼저 뒤 상태로 옮긴다(처음 삭제 때는 이미 그 상태다 — redo 다시 적용). 실패는 항목별
    // Warning이고 없애기는 계속한다(World가 남은 부착을 기록 없이 끊고, undo가 전 상태로 되붙인다).
    // 생성 기록은 지금 부착이 되살릴 상태다(같은 Transaction에서 만든 뒤 바뀌었을 수 있다).
    if (kind_ == Kind::Spawn) {
        if (auto refreshed = attach_.RefreshCurrent(); !refreshed) {
            return refreshed;
        }
    }

    const Result<void> reattached = attach_.MoveAll(true);
    const ErrorCode attachError = reattached ? ErrorCode::None : reattached.Error();
    if (!AnyPresent()) {
        return attachError == ErrorCode::None ? Result<void>::Success()
                                              : Result<void>::Failure(attachError);
    }

    if (auto described = DescribePresent(); !described) {
        (void)attach_.MoveAll(false);
        attach_.ResetMoved();
        return described;
    }

    // 모두 찍은 뒤 모두 파괴한다(17.3절 3단계) — 하나라도 못 찍으면 부착을 되돌리고 아무것도
    // 바꾸지 않는다(17.11절 c3 리뷰 하 4).
    Result<void> prepared = Result<void>::Success();
    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        if (entry->present && !entry->lost && prepared) {
            prepared = Snapshot(*entry);
        }
    }

    if (!prepared) {
        for (UniquePtr<SubtreeEntry>& entry : entries_) {
            if (entry->present) {
                DropSnapshot(*entry);
            }
        }

        (void)attach_.MoveAll(false);
        attach_.ResetMoved();
        return prepared;
    }

    CutRootLinks();

    ErrorCode firstError = ErrorCode::None;
    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        if (!entry->present || entry->lost) {
            continue;
        }

        Result<void> destroyed = Result<void>::Success();
        switch (roots_) {
        case Roots::Actor:
            destroyed = world_.DestroyActor(entry->root, entry->hold);
            break;
        case Roots::LevelScript:
            destroyed = world_.DestroyLevelScript(entry->root, entry->hold);
            break;
        case Roots::Component:
            destroyed = world_.DestroyComponent(entry->root, entry->hold);
            break;
        case Roots::Subobject:
            destroyed = DiscardSubobject(*entry);
            break;
        }

        if (!destroyed) {
            Log::Warning(LogEditorBackend, "{Kind} #{Slot} could not be deleted ({Error})",
                         RootNoun(), entry->root.slot, ErrorCodeName(destroyed.Error()));
            firstError = firstError == ErrorCode::None ? destroyed.Error() : firstError;
            DropSnapshot(*entry);
            continue;
        }

        entry->present = false;
        entry->changed = true;
        reclaimDue_ = true;
    }

    // 정리(이름 놓기 — 17.3절 5단계). 회수는 Finish다.
    if (auto settled = world_.Settle(); !settled) {
        Log::Warning(LogEditorBackend, "Deleting objects could not settle the world ({Error})",
                     ErrorCodeName(settled.Error()));
    }

    // 되살리기는 (owner, 위치) 오름차순이다 — 없앨 때의 색인이라 같은 owner의 여러 항목이 원래
    // 순서로 돌아간다.
    algo::Sort(entries_.View(), [](const UniquePtr<SubtreeEntry>& left,
                                   const UniquePtr<SubtreeEntry>& right) noexcept {
        if (!(left->owner == right->owner)) {
            return ObjectHandleLess(left->owner, right->owner);
        }

        return left->position < right->position;
    });
    if (auto rebuilt = RebuildObjects(); !rebuilt) {
        Log::Warning(LogEditorBackend, "A deleted object list could not be reordered ({Error})",
                     ErrorCodeName(rebuilt.Error()));
    }

    firstError = firstError == ErrorCode::None ? attachError : firstError;
    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

void SubtreeRecord::Finish() noexcept {
    if (!reclaimDue_) {
        return;
    }

    // 동기 회수로 슬롯을 붙잡는다(17.3절 5단계). 회수되지 않은 노드는 회수 대기다.
    reclaimDue_ = false;
    CollectNow(world_, "Deleting objects");

    usize pending = 0;
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        if (entry->present) {
            continue;
        }

        for (const ObjectHandle node : entry->nodes) {
            pending += IsReclaimed(world_, node) ? 0 : 1;
        }
    }

    if (pending > 0) {
        Log::Warning(LogEditorBackend,
                     "{Count} deleted object(s) are not reclaimed yet (still borrowed or pinned); "
                     "undo collects again before restoring them",
                     pending);
    }
}

Result<void> SubtreeRecord::RestoreAll() noexcept {
    lastNative_ = {};
    bool pending = false;
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        if (entry->present) {
            continue;
        }

        for (const ObjectHandle node : entry->nodes) {
            pending = pending || !IsReclaimed(world_, node);
        }
    }

    // 회수 대기 노드는 다시 수집한다(17.3절 5단계 — 그래도 남으면 RestoreActor가 실패한다).
    if (pending) {
        CollectNow(world_, "Restoring objects");
    }

    // 실패한 항목은 없음으로 두고 나머지를 계속 되살린다(첫 오류를 돌려준다 — 같은 방향을 다시
    // 적용하면 남은 항목만 한다). 같은 Level의 뒤 항목은 위치 색인이 실패한 항목 자리를 셈에 넣어
    // 어긋나므로 건너뛴다(17.11절 c2 재검토 — 항목은 (Level, 위치) 순이라 이웃한다).
    ErrorCode firstError = ErrorCode::None;
    ObjectHandle failedOwner{};
    bool anyFailed = false;
    // 아직 되살리지 않은 것을 가리키는 이벤트 연결이다. 모두 되살린 뒤 잇는다.
    Array<GraphDeferredEvent> events(allocator_);
    // 스냅샷을 쓸 때와 같은 한도다.
    const ObjectGraphLimits limits = MakeStructuralGraphLimits();
    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        if (entry->present) {
            continue;
        }

        // 일반 하위 객체는 위치 색인이 없다 — 같은 owner의 뒤 항목도 되살린다.
        if (anyFailed && entry->owner == failedOwner && roots_ != Roots::Subobject) {
            Log::Warning(LogEditorBackend,
                         "{Kind} #{Slot} is not restored because an earlier one of the same owner "
                         "could not be restored",
                         RootNoun(), entry->root.slot);
            continue;
        }

        // 기록 밖에서 다른 레벨 스크립트를 만들었다. Level에는 하나뿐이라 되살릴 자리가 없다.
        // 오류로 두면 이 Transaction에서 undo가 늘 멈추므로 기록 밖에서 없어진 루트처럼 건너뛴다.
        if (roots_ == Roots::LevelScript && !world_.GetLevelScript(entry->owner).IsNull()) {
            Log::Warning(LogEditorBackend,
                         "Level script #{Slot} is not restored because its level got another level "
                         "script outside the transaction history",
                         entry->root.slot);
            continue;
        }

        // 리플렉션 밖 데이터를 로드 뒤·등록 전에 형 hook으로 되읽는다(40장 40.6절 3 — UE
        // PreEditUndo → Serialize → PostEditUndo 순서).
        SubtreeNativeRestore native{world_, entry->nodes.View(), entry->nativeData.View()};
        WorldRestoreLoaded loaded;
        loaded.deferredEvents = &events;
        loaded.limits = &limits;
        if (!entry->nativeData.IsEmpty()) {
            loaded.function = &ReadSubtreeNativeData;
            loaded.user = &native;
        }

        Result<void> restored = Result<void>::Success();
        RootRef<Object> revivedRoot;
        if (roots_ == Roots::Subobject) {
            auto revived = RestoreSubobject(*entry, loaded);
            if (revived) {
                revivedRoot = Move(revived.Value());
            } else {
                restored = Result<void>::Failure(revived.Error());
            }
        } else {
            const auto restore = roots_ == Roots::Actor         ? &World::RestoreActor
                                 : roots_ == Roots::LevelScript ? &World::RestoreLevelScript
                                                                : &World::RestoreComponent;
            auto revived =
                (world_.*restore)(entry->owner, entry->snapshot.View(), entry->imports.View(),
                                  entry->hold, entry->position, loaded);
            if (!revived) {
                restored = Result<void>::Failure(revived.Error());
            }
        }

        if (!restored) {
            Log::Warning(LogEditorBackend, "{Kind} #{Slot} could not be restored ({Error})",
                         RootNoun(), entry->root.slot, ErrorCodeName(restored.Error()));
            firstError = firstError == ErrorCode::None ? restored.Error() : firstError;
            failedOwner = entry->owner;
            anyFailed = true;
            continue;
        }

        // 노드 순서로 다시 링크한 자식 목록을 원래 순서로 맞춘다(부착 기록보다 먼저 — 17.11절 c3
        // 리뷰).
        RestoreOrders(*entry);
        // native 편집 데이터는 등록 전 콜백에서 읽었다. 실패해도 객체는 되살아난 채다(native
        // 상태만 형이 정한 빈 상태) — 구조 실패가 아니라 LastNativeData로 센다(40.6절 3).
        if (native.error != ErrorCode::None) {
            Log::Error(LogEditorBackend,
                       "Native edit data of {Kind} #{Slot} could not be restored ({Error})",
                       RootNoun(), entry->root.slot, ErrorCodeName(native.error));
            ++lastNative_.failed;
            if (lastNative_.error == ErrorCode::None) {
                lastNative_.error = native.error;
            }
        }

#if ROCKS_WITH_EDITOR_DATA
        if (entry->hiddenInEditor) {
            auto hidden = world_.With<Actor>(entry->root, [](Actor& actor) noexcept {
                actor.SetTemporarilyHiddenInEditor(true);
            });
            if (!hidden) {
                Log::Warning(LogEditorBackend,
                             "{Kind} #{Slot} is restored but could not be hidden again ({Error})",
                             RootNoun(), entry->root.slot, ErrorCodeName(hidden.Error()));
            }
        }
#endif

        // 되살린 뒤 남은 등록은 같은 객체의 다음 삭제를 막는다 — 곧바로 놓는다(17.8절).
        DropSnapshot(*entry);
        entry->hold.Release();
        entry->present = true;
        entry->changed = true;
        // 일반 하위 객체는 되살린 루트를 있음 고정으로 쥔다(40.13절 3 — 값 단계가 다시 잇기 전 같은
        // 적용 안 회수에도 산다). 다른 종류는 비었다.
        entry->presentPin = Move(revivedRoot);
    }

    if (auto linked = links_.Restore(); !linked && firstError == ErrorCode::None) {
        firstError = linked.Error();
    }

    (void)BindDeferredEvents(world_.Objects(), world_.Access(), events.View(), true);

    // 되살린 뒤 부착을 전 상태로 옮긴다(되살리지 못한 노드가 낀 항목은 항목별 실패다).
    const Result<void> reattached = attach_.MoveAll(false);
    if (!reattached && firstError == ErrorCode::None) {
        firstError = reattached.Error();
    }

    return firstError == ErrorCode::None ? Result<void>::Success()
                                         : Result<void>::Failure(firstError);
}

bool SubtreeRecord::AnyPresent() const noexcept {
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        if (entry->present && !entry->lost) {
            return true;
        }
    }

    return false;
}

bool SubtreeRecord::AnyAbsent() const noexcept {
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        if (!entry->present) {
            return true;
        }
    }

    return false;
}

Result<void> SubtreeRecord::CheckApply() const noexcept {
    if (auto settled = world_.CheckSettle(); !settled) {
        return settled;
    }

    return world_.Objects().CheckCollectSafepoint(world_.Access());
}

Result<void> SubtreeRecord::Prepare() noexcept {
    return DescribeEntries(DescribeMode::Prepare);
}

Result<void> SubtreeRecord::Apply(bool toRedoSide) noexcept {
    lastNative_ = {};
    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        entry->changed = false;
    }

    // redo 쪽은 작업 전 상태다: 삭제면 있음, Spawn이면 없음. 이미 그 쪽인 항목은 그대로다.
    const bool wantPresent = toRedoSide == (kind_ == Kind::Destroy);
    return wantPresent ? RestoreAll() : Detach();
}

usize SubtreeRecord::AppendChanged(Array<ObjectHandle>& revived,
                                   Array<ObjectHandle>& removed) const noexcept {
    usize changed = 0;
    Result<void> listed = Result<void>::Success();
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        if (!entry->changed) {
            continue;
        }

        changed += entry->nodes.Size();
        if (listed) {
            listed = (entry->present ? revived : removed).TryAppend(entry->nodes.View());
        }
    }

    // 부착 변경은 바꾼 수에만 센다(통지는 SceneComponent 경로). 자리는 기록부가 확보했다(Prepare 뒤
    // Objects() 합) — 넘치면 계약이 어긋났다.
    changed += attach_.MovedCount();
    if (!listed) {
        Log::Warning(LogEditorBackend,
                     "Objects changed by a structural undo could not be listed ({Error}); "
                     "listeners may miss them",
                     ErrorCodeName(listed.Error()));
    }

    return changed;
}

bool SubtreeRecord::Covers(ObjectHandle handle) const noexcept {
    return algo::BinarySearch(covered_.View(), handle, &ObjectHandleLess) != algo::NotFound;
}

usize SubtreeRecord::BoxCount() const noexcept {
    return entries_.Size() + attach_.EntryCount();
}

Span<const ObjectHandle> SubtreeRecord::Objects() const noexcept {
    return objects_.View();
}

Span<const ObjectHandle> SubtreeRecord::CreatedObjects() const noexcept {
    return kind_ == Kind::Spawn ? objects_.View() : Span<const ObjectHandle>();
}

void SubtreeRecord::ReleaseCoveredPins(const StructuralStep& covering) noexcept {
    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        for (usize index = entry->pins.Size(); index > 0; --index) {
            if (covering.Covers(entry->pins[index - 1].Handle())) {
                (void)entry->pins.TryRemoveAtSwap(index - 1, 1);
            }
        }

        // covering이 이 루트를 없앴으면 놓고 되살렸으면 다시 쥔다(40.13절 3).
        if (roots_ == Roots::Subobject && covering.Covers(entry->root)) {
            SyncPresentPinOrWarn(*entry);
        }
    }
}

void SubtreeRecord::RefreshPins(const TransactionHistory& history) noexcept {
    for (UniquePtr<SubtreeEntry>& entry : entries_) {
        if (entry->present) {
            SyncPresentPinOrWarn(*entry);
            continue;
        }

        entry->pins.Clear();
        usize failed = 0;
        ErrorCode firstError = ErrorCode::None;
        if (auto reserved = entry->pins.TryReserve(entry->strongImports.Size()); !reserved) {
            failed = entry->strongImports.Size();
            firstError = reserved.Error();
        }

        for (usize index = 0; failed == 0 && index < entry->strongImports.Size(); ++index) {
            const ObjectHandle target = entry->strongImports[index];
            if (history.IsCovered(target)) {
                continue;
            }

            auto pin = world_.Objects().TryPin<Object>(world_.Access(), target);
            if (!pin) {
                ++failed;
                firstError = firstError == ErrorCode::None ? pin.Error() : firstError;
                continue;
            }

            (void)entry->pins.TryPushBack(Move(pin.Value()));
        }

        if (failed != 0) {
            Log::Warning(LogEditorBackend,
                         "{Count} object(s) referenced by deleted {Kind} #{Slot} could not be kept "
                         "alive again ({Error}); restoring it may fail",
                         failed, RootNoun(), entry->root.slot, ErrorCodeName(firstError));
        }
    }
}

Result<void> SubtreeRecord::SyncPresentPin(SubtreeEntry& entry) noexcept {
    if (roots_ != Roots::Subobject) {
        return Result<void>::Success();
    }

    // 자리(Outer 사슬의 Actor)가 없어진 루트는 쥐지 않는다 — 기록 없이 지운 Actor의 저장소를 이
    // 고정이 붙잡지 않게(40.13절 3).
    const bool keep = entry.present && !entry.lost && CheckSubobjectPlace(world_, entry.root);
    if (!keep) {
        entry.presentPin.Reset();
        return Result<void>::Success();
    }

    if (entry.presentPin.IsValid()) {
        return Result<void>::Success();
    }

    auto pin = world_.Objects().TryPin<Object>(world_.Access(), entry.root);
    if (!pin) {
        return Result<void>::Failure(pin.Error());
    }

    entry.presentPin = Move(pin.Value());
    return Result<void>::Success();
}

void SubtreeRecord::SyncPresentPinOrWarn(SubtreeEntry& entry) noexcept {
    if (auto synced = SyncPresentPin(entry); !synced) {
        Log::Warning(LogEditorBackend,
                     "Subobject #{Slot} of a structural record could not be kept alive ({Error}); "
                     "it is reclaimed unless something else references it",
                     entry.root.slot, ErrorCodeName(synced.Error()));
    }
}

Result<void> SubtreeRecord::DiscardSubobject(SubtreeEntry& entry) noexcept {
    // 노드 목록(Describe의 CollectSubtree)의 슬롯을 붙잡은 뒤 Discard한다 — 이름 열쇠는 등록 때
    // 읽고(17.4절), Discard는 이름 색인·자식 고리에서 부분 트리를 바로 뺀다(레벨 저장의
    // CollectInners에 없다). 실패하면 붙잡은 등록을 놓고 아무것도 바꾸지 않는다.
    ObjectRegistry& objects = world_.Objects();
    auto held = objects.HoldSlots(world_.Access(), entry.nodes.View());
    if (!held) {
        return Result<void>::Failure(held.Error());
    }

    if (auto discarded = objects.Discard(world_.Access(), entry.root); !discarded) {
        return discarded;
    }

    entry.hold = Move(held.Value());
    // 회수(Finish)가 막히지 않게 자기 고정을 놓는다.
    entry.presentPin.Reset();
    return Result<void>::Success();
}

Result<RootRef<Object>> SubtreeRecord::RestoreSubobject(SubtreeEntry& entry,
                                                        const WorldRestoreLoaded& loaded) noexcept {
    // owner 자리가 없어졌으면(기록 밖에서 지운 Actor 아래 등) 되살리지 않는다(40.13절 2).
    if (auto placed = CheckSubobjectPlace(world_, entry.owner); !placed) {
        return Result<RootRef<Object>>::Failure(placed.Error());
    }

    ObjectRegistry& objects = world_.Objects();
    ObjectAccessScope scope(world_.Access());
    // WorldOnly 생성 키를 주지 않는다 — 장부 형 노드는 로드가 거부한다(40.13절 2).
    ObjectGraphLoadOptions options;
    options.limits = *loaded.limits;
    options.baseOuter = entry.owner;
    options.imports = entry.imports.View();
    options.revive = &entry.hold;
    options.keepUnresolvedEventBindings = true;
    options.deferredEvents = loaded.deferredEvents;
    auto root = LoadObjectGraph(allocator_, objects, objects.Types(), world_.Access(),
                                entry.snapshot.View(), Move(options));
    if (!root) {
        return root;
    }

    // 되살린 루트가 그 슬롯이고 Outer가 owner이며 장부 형 노드가 없는지 본다(어긋나면 로드한 것을
    // 버린다 — 회수 뒤 슬롯이 다시 붙잡혀 다시 시도할 수 있다).
    const ObjectHandle restored = root.Value().Handle();
    auto outer = objects.GetOuter(world_.Access(), restored);
    bool valid = restored == entry.root && SubtreeHoldHas(entry.hold, restored) && outer &&
                 outer.Value() == entry.owner;
    for (usize index = 0; valid && index < entry.nodes.Size(); ++index) {
        auto ledger = IsWorldLedgerObject(world_, entry.nodes[index]);
        valid = ledger && !ledger.Value();
    }

    if (!valid) {
        if (auto discarded = objects.Discard(world_.Access(), restored); !discarded) {
            Log::Error(LogEditorBackend,
                       "A subobject restored against its record could not be discarded ({Error}); "
                       "it stays until it is reclaimed",
                       ErrorCodeName(discarded.Error()));
        }

        return Result<RootRef<Object>>::Failure(ErrorCode::InvalidArgument);
    }

    if (loaded.function != nullptr) {
        loaded.function(loaded.user);
    }

    return root;
}

StructuralNativeData SubtreeRecord::LastNativeData() const noexcept {
    return lastNative_;
}

usize SubtreeRecord::SnapshotBytes() const noexcept {
    usize bytes = 0;
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        bytes += entry->snapshot.Size() + entry->nativeData.Size();
    }

    return bytes;
}

void SubtreeRecord::VisitPackageAnchors(PackageAnchorVisitor& visitor) const noexcept {
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        if (!entry->owner.IsNull()) {
            visitor.Visit(entry->owner);
        }
    }

    attach_.VisitPackageAnchors(visitor);
}

Result<void> SubtreeRecord::VisitClaims(StepClaimVisitor& visitor) const noexcept {
    Array<ObjectHandle> now(allocator_);
    for (const UniquePtr<SubtreeEntry>& entry : entries_) {
        for (const ObjectHandle node : entry->nodes) {
            visitor.Visit(StepClaim{node, {}, StepClaimKind::Exists});
        }

        // 기록한 뒤 안에 더한 객체도 함께 없어진다.
        if (entry->present && !entry->lost && IsRootLive(*entry)) {
            now.Clear();
            if (auto collected = world_.CollectSubtree(entry->root, now); !collected) {
                return collected;
            }

            for (const ObjectHandle node : now) {
                visitor.Visit(StepClaim{node, {}, StepClaimKind::Exists});
            }
        }

        if (!entry->owner.IsNull()) {
            visitor.Visit(StepClaim{entry->owner, {}, StepClaimKind::Inside});
        }
    }

    return attach_.VisitClaims(visitor);
}

} // namespace rocks::editor::detail
