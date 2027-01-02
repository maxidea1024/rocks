#include <AssetRuntime/AssetManager.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectSlotHold.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSpawn.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 추적 인스턴스를 World에서 통째로 없애고 되살리는 길이다(Docs/Design/Prefab/38-Pf10Stages.ko.md
// 16.45.17절 — 편집기 삭제와 그 undo). 객체의 값은 부르는 쪽의 그래프 스냅샷이 옮긴다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabInstanceRemoval{"Prefab"};

// node가 World에서 살아 있는지다. 파괴를 기다리는 Component와 그 아래 객체는 사용자가 지운 것이다.
bool IsLiveNode(World& world, ObjectHandle node) noexcept {
    if (node.IsNull()) {
        return false;
    }

    auto lifecycle = world.Objects().InspectLifecycle(world.Access(), node);
    if (!lifecycle || lifecycle.Value() != ObjectLifecycle::Alive) {
        return false;
    }

    // Outer 사슬은 유한하다(Actor에서 끝난다).
    for (ObjectHandle current = node; !current.IsNull();) {
        auto state = world.GetComponentState(current);
        if (state && state.Value() == ComponentState::PendingDestroy) {
            return false;
        }

        auto outer = world.Objects().GetOuter(world.Access(), current);
        if (!outer) {
            return false;
        }

        current = outer.Value();
    }

    return true;
}

// 만든 객체가 살아 있는지다(아직 World에 넣지 않았다).
bool IsCreated(World& world, ObjectHandle node) noexcept {
    auto lifecycle = world.Objects().InspectLifecycle(world.Access(), node);
    return lifecycle && lifecycle.Value() == ObjectLifecycle::Alive;
}

// actor 최상위 루트의 앵커 frame이다(루트나 앵커가 없으면 항등).
ComponentAnchorFrame RootFrameOf(World& world, ObjectHandle actor) noexcept {
    auto root =
        world.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
    if (!root || root.Value().IsNull()) {
        return ComponentAnchorFrame{};
    }

    auto frame = world.GetComponentAnchorFrame(root.Value());
    return frame ? frame.Value() : ComponentAnchorFrame{};
}

} // namespace

Result<void> PrefabWorld::RemoveInstance(PrefabInstanceId id, ObjectSlotHold& hold,
                                         PrefabRemovedInstance& out) noexcept {
    out = PrefabRemovedInstance(allocator_);
    if (FindInstance(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    const uint32 slot = id.slot - 1;
    PrefabInstanceRecord& record = *instances_[slot].record;
    const uint32* usage = index_.Find(record.asset.value);
    if (usage == nullptr) {
        Log::Error(LogPrefabInstanceRemoval,
                   "Prefab instance {Instance} has no ledger entry for prefab {Prefab}; it cannot "
                   "be removed",
                   record.instanceGuid, record.asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // --- 되살릴 때 쓸 것을 모은다(아무것도 바꾸지 않는다) ---
    PrefabRemovedInstance removed(allocator_);
    Array<ObjectHandle> live(allocator_);
    Result<void> reserved = live.TryReserve(record.actors.Size());
    if (reserved) {
        reserved = removed.entityIds.TryReserve(record.actors.Size());
    }

    if (reserved) {
        reserved = removed.rootFrames.TryReserve(record.actors.Size());
    }

    if (reserved) {
        reserved = removed.liveNodes.TryReserve(record.nodes.Size());
    }

    if (reserved) {
        reserved = removed.liveAdded.TryReserve(record.added.Size());
    }

    if (!reserved) {
        return reserved;
    }

    // 살아 있는 Actor = 이 항목의 장부 칸을 가진 World 레코드다(정리된 Actor는 칸이 없다).
    for (const ObjectHandle actor : record.actors) {
        if (world_->GetActorLedgerInstance(actor) != id.slot) {
            continue;
        }

        auto entity =
            world_->With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
        if (!entity) {
            return Result<void>::Failure(entity.Error());
        }

        (void)live.TryPushBack(actor);
        (void)removed.entityIds.TryPushBack(entity.Value());
        (void)removed.rootFrames.TryPushBack(RootFrameOf(*world_, actor));
        removed.fromLevel = removed.fromLevel || world_->IsActorFromLevel(actor);
    }

    if (live.IsEmpty()) {
        Log::Error(LogPrefabInstanceRemoval,
                   "Prefab instance {Instance} has no live actor; a tracked instance without "
                   "actors should have been dropped",
                   record.instanceGuid);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < record.nodes.Size(); ++index) {
        if (IsLiveNode(*world_, record.nodes[index])) {
            (void)removed.liveNodes.TryPushBack(static_cast<uint32>(index));
        }
    }

    for (usize index = 0; index < record.added.Size(); ++index) {
        if (IsLiveNode(*world_, record.added[index].handle)) {
            (void)removed.liveAdded.TryPushBack(static_cast<uint32>(index));
        }
    }

    // 자리가 lease를 쥐면 사본을 뜬다. 없는 동안 다른 인스턴스가 모두 사라져도 같은 상주를 얻는다.
    const Usage& held = usages_[*usage];
    if (held.lease.IsValid()) {
        auto duplicated = assets_->DuplicateLease(held.lease);
        if (!duplicated) {
            return Result<void>::Failure(duplicated.Error());
        }

        removed.lease = Move(duplicated.Value());
    }

    // --- 없앤다. 여기까지 실패하면 아무것도 바뀌지 않았다 ---
    if (auto destroyed = world_->DestroyActors(live.View(), hold); !destroyed) {
        return destroyed;
    }

    // 장부 칸은 World가 비웠으므로 통지가 오지 않는다. 계수와 항목은 여기서 내린다.
    Release(*usage, static_cast<uint32>(live.Size()));
    record.liveActors = static_cast<uint32>(live.Size());
    record.actors = Move(live);
    removed.record = Move(instances_[slot].record);
    (void)instanceIndex_.Erase(removed.record->key);
    ++instances_[slot].generation;
    if (!freeInstances_.TryPushBack(slot)) {
        // 빈 자리 목록이 자라지 못했다 — 그 자리는 다시 쓰지 않는다(표는 맞다).
        Log::Warning(LogPrefabInstanceRemoval,
                     "Prefab world could not recycle a tracked instance slot; it is skipped");
    }

    out = Move(removed);
    return Result<void>::Success();
}

Result<PrefabInstanceId> PrefabWorld::RestoreInstance(PrefabRemovedInstance& removed,
                                                      Span<RootRef<Object>> roots) noexcept {
    using Out = Result<PrefabInstanceId>;
    const auto discard = [&](ErrorCode error) noexcept {
        world_->DiscardUnadopted(roots);
        return Out::Failure(error);
    };

    if (world_->Kind() != WorldKind::Editor) {
        return discard(ErrorCode::Unsupported);
    }

    if (removed.record.Get() == nullptr || roots.IsEmpty() ||
        removed.entityIds.Size() != removed.record->actors.Size() ||
        removed.rootFrames.Size() != removed.record->actors.Size()) {
        return discard(ErrorCode::InvalidArgument);
    }

    // --- 준비(할당은 여기서 끝낸다) ---
    PrefabInstanceRecord& record = *removed.record;
    Array<ObjectHandle> actors(allocator_);
    Array<Guid> entityIds(allocator_);
    Array<ComponentAnchorFrame> frames(allocator_);
    Array<uint32> lostNodes(allocator_);
    Array<uint32> lostAdded(allocator_);
    if (!actors.TryReserve(roots.Size()) || !entityIds.TryReserve(roots.Size()) ||
        !frames.TryReserve(roots.Size()) || !lostNodes.TryReserve(removed.liveNodes.Size()) ||
        !lostAdded.TryReserve(removed.liveAdded.Size())) {
        return discard(ErrorCode::OutOfMemory);
    }

    // roots는 actors의 순서다(만들지 못한 Actor는 건너뛴다).
    for (usize index = 0; index < record.actors.Size() && actors.Size() < roots.Size(); ++index) {
        if (roots[actors.Size()].Handle() == record.actors[index]) {
            (void)actors.TryPushBack(record.actors[index]);
            (void)entityIds.TryPushBack(removed.entityIds[index]);
            (void)frames.TryPushBack(removed.rootFrames[index]);
        }
    }

    if (actors.Size() != roots.Size()) {
        return discard(ErrorCode::InvalidArgument);
    }

    for (const uint32 node : removed.liveNodes) {
        if (!IsCreated(*world_, record.nodes[node])) {
            (void)lostNodes.TryPushBack(node);
        }
    }

    for (const uint32 node : removed.liveAdded) {
        if (!IsCreated(*world_, record.added[node].handle)) {
            (void)lostAdded.TryPushBack(node);
        }
    }

    // 등록 hook이 실패하면 파괴를 기다리는 Actor의 통지를 이 항목이 받는다. 그래서 진짜 항목을 바로
    // 돌려받고 열쇠도 바로 비운다. 열쇠가 빈 항목은 아무도 찾지 못한다.
    auto stand = UniquePtr<PrefabInstanceRecord>::TryMake(allocator_, allocator_);
    if (!stand) {
        return discard(stand.Error());
    }

    stand.Value()->instanceGuid = record.instanceGuid;
    stand.Value()->asset = record.asset;
    stand.Value()->archetype = record.archetype;

    // --- 장부에 넣는다 ---
    const uint32* existing = index_.Find(record.asset.value);
    const bool filledLease =
        existing != nullptr && removed.lease.IsValid() && !usages_[*existing].lease.IsValid();
    auto usage = Acquire(record.asset, removed.lease.IsValid() ? &removed.lease : nullptr);
    if (!usage) {
        return discard(usage.Error());
    }

    const uint32 count = static_cast<uint32>(actors.Size());
    const auto releaseUsage = [&](uint32 live) noexcept {
        if (filledLease) {
            usages_[usage.Value()].lease = AssetLease{};
        }

        Release(usage.Value(), live);
    };
    auto taken = TakeInstanceSlot(record.key);
    if (!taken) {
        releaseUsage(0);
        return discard(taken.Error());
    }

    const uint32 slot = taken.Value();
    Array<ObjectHandle> before = Move(record.actors);
    const uint32 liveBefore = record.liveActors;
    record.actors = Move(actors);
    record.liveActors = count;
    instances_[slot].record = Move(removed.record);
    usages_[usage.Value()].live += count;
    PrefabInstanceRecord& entry = *instances_[slot].record;
    // 항목을 removed로 되돌린다. 자리에는 stand를 두거나(통지를 기다림) 비운다.
    const auto takeBack = [&]() noexcept {
        removed.record = Move(instances_[slot].record);
        removed.record->actors = Move(before);
        removed.record->liveActors = liveBefore;
        (void)instanceIndex_.Erase(removed.record->key);
        ++instances_[slot].generation;
    };

    ActorAdoptGroup group;
    group.actorCount = count;
    group.transformMode = ActorAdoptTransform::Anchor;
    group.transform = entry.transform;
    group.attachParent = entry.attachParent;
    group.ledgerEntry = usage.Value() + 1;
    group.ledgerInstance = slot + 1;
    ActorAdoptOptions options;
    options.level = entry.level;
    options.list = ActorAdoptList::Spawned;
    options.entityIds = entityIds.View();
    options.groups = Span<const ActorAdoptGroup>(&group, 1);
    options.rootFrames = frames.View();
    options.fromLevel = removed.fromLevel;
    uint8 groupFailed = 0;
    auto adopted = world_->AdoptActors(roots, options, Span<uint8>(&groupFailed, 1));
    if (!adopted) {
        // Actor는 World에 들지 않았으므로 통지도 오지 않는다.
        takeBack();
        if (!freeInstances_.TryPushBack(slot)) {
            Log::Warning(LogPrefabInstanceRemoval,
                         "Prefab world could not recycle a tracked instance slot; it is skipped");
        }

        releaseUsage(count);
        return discard(adopted.Error());
    }

    // 편입은 파괴를 요청만 하고 정리하지 않는다. 그래서 항목이 그대로 있다.
    if (instances_[slot].record.Get() != &entry) {
        platform::Fatal("Prefab instance was dropped while it was being restored");
    }

    if (groupFailed != 0) {
        stand.Value()->liveActors = entry.liveActors;
        takeBack();
        instances_[slot].record = Move(stand.Value());
        return Out::Failure(ErrorCode::DependencyFailed);
    }

    // --- 여기부터 실패하지 않는다 ---
    ++restored_;
    for (const uint32 node : lostNodes) {
        entry.nodes[node] = ObjectHandle{};
    }

    for (const uint32 node : lostAdded) {
        entry.added[node].handle = ObjectHandle{};
    }

    KeepLostNodes(entry, lostNodes.View(), lostAdded.View(), false);
    removed = PrefabRemovedInstance(allocator_);
    if (!lostNodes.IsEmpty()) {
        // 없는 동안 클래스가 선언을 잃었으면 그때의 정리가 이 항목을 보지 못했다.
        regenerated_ = true;
        (void)RefreshVanishedInstances();
    }

    return Out::Success(PrefabInstanceId{slot + 1, instances_[slot].generation});
}

} // namespace rocks
