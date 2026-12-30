#include <AssetRuntime/AssetManager.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>

// 추적 항목 떼기·다시 넣기다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.4절 — 편집기 Unpack과 그
// undo). 객체는 그대로 두고 World Level 목록·장부 칸·원형 사용 계수·추적 표만 옮긴다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabInstanceDetach{"Prefab"};

} // namespace

Result<PrefabDetachedInstance> PrefabWorld::DetachInstance(PrefabInstanceId id) noexcept {
    using Out = Result<PrefabDetachedInstance>;
    if (FindInstance(id) == nullptr) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    const uint32 slot = id.slot - 1;
    PrefabInstanceRecord& record = *instances_[slot].record;
    const uint32* usage = index_.Find(record.asset.value);
    if (usage == nullptr) {
        Log::Error(LogPrefabInstanceDetach,
                   "Prefab instance {Instance} has no ledger entry for prefab {Prefab}; it cannot "
                   "be detached",
                   record.instanceGuid, record.asset.value);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 살아 있는 Actor = 이 항목의 장부 칸을 가진 World 레코드다(정리된 Actor는 칸이 없다).
    Array<ObjectHandle> live(allocator_);
    if (auto reserved = live.TryReserve(record.actors.Size()); !reserved) {
        return Out::Failure(reserved.Error());
    }

    for (const ObjectHandle actor : record.actors) {
        if (world_->GetActorLedgerInstance(actor) == id.slot) {
            (void)live.TryPushBack(actor);
        }
    }

    if (live.IsEmpty()) {
        Log::Error(LogPrefabInstanceDetach,
                   "Prefab instance {Instance} has no live actor; a tracked instance without "
                   "actors should have been dropped",
                   record.instanceGuid);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    // 자리가 lease를 쥐면 언제나 사본을 뜬다 — 계수가 0이 되거나 뒤에 다른 인스턴스가 모두 사라져
    // 자리가 lease를 반납해도 다시 넣기가 같은 상주를 얻는다(되돌림의 다시 떼기도 같은 lease를
    // 돌려받는다).
    const uint32 count = static_cast<uint32>(live.Size());
    PrefabDetachedInstance out;
    const Usage& held = usages_[*usage];
    if (held.lease.IsValid()) {
        auto duplicated = assets_->DuplicateLease(held.lease);
        if (!duplicated) {
            return Out::Failure(duplicated.Error());
        }

        out.lease = Move(duplicated.Value());
    }

    if (auto moved = world_->MoveActorsToList(live.View(), ActorAdoptList::Placed); !moved) {
        return Out::Failure(moved.Error());
    }

    // 여기부터 실패하지 않는다(줄이기·지우기는 할당하지 않는다).
    Release(*usage, count);
    record.actors.Clear();
    for (const ObjectHandle actor : live) {
        (void)record.actors.TryPushBack(actor);
    }

    record.liveActors = count;
    InstanceSlot& entry = instances_[slot];
    (void)instanceIndex_.Erase(entry.record->key);
    out.record = Move(entry.record);
    ++entry.generation;
    if (!freeInstances_.TryPushBack(slot)) {
        // 빈 자리 목록이 자라지 못했다 — 그 자리는 다시 쓰지 않는다(표는 맞다).
        Log::Warning(LogPrefabInstanceDetach,
                     "Prefab world could not recycle a tracked instance slot; it is skipped");
    }

    return Out::Success(Move(out));
}

Result<PrefabInstanceId> PrefabWorld::AttachInstance(PrefabDetachedInstance& detached) noexcept {
    using Out = Result<PrefabInstanceId>;
    UniquePtr<PrefabInstanceRecord>& record = detached.record;
    if (record.Get() == nullptr || record->actors.IsEmpty() ||
        record->liveActors != record->actors.Size()) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (instanceIndex_.Find(record->key) != nullptr) {
        return Out::Failure(ErrorCode::AlreadyExists);
    }

    // 이미 있는 자리에 lease가 없으면 Acquire가 사본을 채운다 — 실패하면 그 채움도 되돌린다.
    const uint32* existing = index_.Find(record->asset.value);
    const bool filledLease =
        existing != nullptr && detached.lease.IsValid() && !usages_[*existing].lease.IsValid();
    auto usage = Acquire(record->asset, detached.lease.IsValid() ? &detached.lease : nullptr);
    if (!usage) {
        return Out::Failure(usage.Error());
    }

    // 새로 만든 사용 자리(계수 0)는 실패 때 비운다(계수 0을 내리면 자리를 지운다). 이미 있던
    // 자리는 계수가 0보다 크다 — spawn 도중(계수 0인 자리가 잠시 있다)에는 부르지 않는다는 전제다.
    auto releaseUsage = [&]() noexcept {
        if (filledLease) {
            usages_[usage.Value()].lease = AssetLease{};
        }

        Release(usage.Value(), 0);
    };
    const bool reuse = !freeInstances_.IsEmpty();
    uint32 slot = 0;
    if (reuse) {
        slot = freeInstances_[freeInstances_.Size() - 1];
    } else {
        if (instances_.Size() >= NumericLimits<uint32>::Max() - 1) {
            releaseUsage();
            return Out::Failure(ErrorCode::CapacityExceeded);
        }

        slot = static_cast<uint32>(instances_.Size());
        if (!instances_.TryPushBack(InstanceSlot{})) {
            releaseUsage();
            return Out::Failure(ErrorCode::OutOfMemory);
        }
    }

    auto dropSlot = [&]() noexcept {
        if (!reuse) {
            (void)instances_.TryRemoveAt(slot);
        }
    };
    if (auto inserted = instanceIndex_.Insert(record->key, slot); !inserted) {
        dropSlot();
        releaseUsage();
        return Out::Failure(inserted.Error());
    }

    if (auto moved = world_->MoveActorsToList(record->actors.View(), ActorAdoptList::Spawned,
                                              usage.Value() + 1, slot + 1);
        !moved) {
        (void)instanceIndex_.Erase(record->key);
        dropSlot();
        releaseUsage();
        return Out::Failure(moved.Error());
    }

    // 여기부터 실패하지 않는다.
    if (reuse) {
        (void)freeInstances_.TryRemoveAt(freeInstances_.Size() - 1);
    }

    usages_[usage.Value()].live += record->liveActors;
    instances_[slot].record = Move(record);
    detached.lease = AssetLease{};
    return Out::Success(PrefabInstanceId{slot + 1, instances_[slot].generation});
}

} // namespace rocks
