#include <AssetRuntime/AssetManager.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabPlacement.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>

// 추적 항목 나누기·되돌리기다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O5 — 편집기 한 층
// 풀기와 그 undo). 객체는 그대로 두고 World 장부 칸·Level 목록·원형 사용 계수·추적 표만 옮긴다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabInstanceSplit{"Prefab"};

// 원형 사용 자리 하나의 얻기 기록이다(실패 때 되돌린다).
struct SplitUsageClaim {
    uint32 slot = 0;
    // 이번에 새로 만든 자리다(되돌리면 비운다).
    bool created = false;
    // 이미 있던 lease 없는 자리에 lease 사본을 채웠다(되돌리면 비운다).
    bool filledLease = false;
};

} // namespace

Result<PrefabSplitState> PrefabWorld::SplitInstance(PrefabInstanceId id,
                                                    Span<const ObjectHandle> bodyActors,
                                                    Span<PrefabSplitPart> parts) noexcept {
    using Out = Result<PrefabSplitState>;
    if (FindInstance(id) == nullptr) {
        Log::Error(LogPrefabInstanceSplit, "Prefab instance split got a stale instance id");
        return Out::Failure(ErrorCode::StaleHandle);
    }

    const uint32 slot = id.slot - 1;
    PrefabInstanceRecord& record = *instances_[slot].record;
    auto contract = [&](const char* what) noexcept {
        Log::Error(LogPrefabInstanceSplit, "Prefab instance {Instance} cannot be split: {What}",
                   record.instanceGuid, StringView(what));
        return Out::Failure(ErrorCode::InvalidArgument);
    };
    const uint32* found = index_.Find(record.asset.value);
    if (found == nullptr) {
        return contract("it has no ledger entry for its prefab");
    }

    // 자리 번호를 값으로 쥔다(뒤 Acquire가 색인을 다시 만들 수 있다).
    const uint32 usage = *found;

    // --- 검사: 살아 있는 Actor를 bodyActors와 parts가 겹침 없이 다 나눈다 ---
    HashSet<ObjectHandle> live(allocator_);
    Array<ObjectHandle> liveOrder(allocator_);
    if (!live.Reserve(record.actors.Size()) || !liveOrder.TryReserve(record.actors.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (const ObjectHandle actor : record.actors) {
        if (world_->GetActorLedgerInstance(actor) == id.slot) {
            (void)live.Add(actor);
            (void)liveOrder.TryPushBack(actor);
        }
    }

    if (liveOrder.IsEmpty()) {
        return contract("it has no live actor");
    }

    HashSet<ObjectHandle> claimed(allocator_);
    HashSet<Guid> keys(allocator_);
    if (!claimed.Reserve(liveOrder.Size()) || !keys.Reserve(parts.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    auto claim = [&](ObjectHandle actor) noexcept -> bool {
        if (!live.Contains(actor)) {
            return false;
        }

        auto added = claimed.Add(actor);
        return added && added.Value() == InsertOutcome::Inserted;
    };
    for (const ObjectHandle actor : bodyActors) {
        if (!claim(actor)) {
            return contract("a body actor is not a live actor of the instance or repeats");
        }
    }

    // J는 I와 같은 Level에 놓이므로 열쇠도 그 Level의 레벨 인스턴스 Guid로 만든다. 구운 레벨
    // 인스턴스의 I면 J도 같은 levelInstanceGuid를 지닌다(Docs/Design/WorldStreaming 3.8절 9).
    auto owner = record.levelInstanceGuid != Guid{}
                     ? Result<Guid>::Success(record.levelInstanceGuid)
                     : world_->GetLevelInstanceGuid(record.level);
    if (!owner) {
        return Out::Failure(owner.Error());
    }

    usize retagCount = 0;
    for (const PrefabSplitPart& part : parts) {
        const PrefabInstanceRecord* next = part.record.Get();
        if (next == nullptr || next->actors.IsEmpty() || next->liveActors != next->actors.Size() ||
            next->instanceGuid == Guid{} || next->archetype.Get() == nullptr ||
            next->asset.IsNull()) {
            return contract("a remaining instance record is incomplete");
        }

        if (next->level != record.level || next->levelInstanceGuid != record.levelInstanceGuid ||
            next->key != PrefabInstanceKey(owner.Value(), next->instanceGuid)) {
            return contract("a remaining instance is not keyed in the level of the instance");
        }

        if (!IsCanonicalPrefabEntityFrame(next->instanceGuid, next->entityFrame.View())) {
            return contract("a remaining instance entity frame is not canonical");
        }

        auto added = keys.Add(next->key);
        if (!added) {
            return Out::Failure(added.Error());
        }

        if (added.Value() != InsertOutcome::Inserted) {
            return contract("two remaining instances share a key");
        }

        if (instanceIndex_.Find(next->key) != nullptr) {
            return Out::Failure(ErrorCode::AlreadyExists);
        }

        for (const ObjectHandle actor : next->actors) {
            if (!claim(actor)) {
                return contract("a remaining instance actor is not a live actor of the instance "
                                "or repeats");
            }
        }

        retagCount += next->actors.Size();
    }

    if (claimed.Count() != liveOrder.Size()) {
        return contract("some live actors are neither body actors nor remaining instance actors");
    }

    // --- 용량: 결과·J 자리·색인·장부 칸 목록(바꾸기 뒤로는 할당하지 않는다) ---
    if (instances_.Size() + parts.Size() >= NumericLimits<uint32>::Max() - 1) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    PrefabSplitState state(allocator_);
    Array<ActorLedgerRetag> retags(allocator_);
    Array<ActorLedgerRetag> undoRetags(allocator_);
    Array<SplitUsageClaim> claims(allocator_);
    Array<uint32> targets(allocator_);
    if (!state.bodyActors.TryAppend(bodyActors) || !state.parts.TryReserve(parts.Size()) ||
        !retags.TryReserve(retagCount) || !undoRetags.TryReserve(retagCount) ||
        !claims.TryReserve(parts.Size()) || !targets.TryReserve(parts.Size()) ||
        !instances_.TryReserve(instances_.Size() + parts.Size()) ||
        !instanceIndex_.Reserve(instanceIndex_.Count() + parts.Size()) ||
        !freeInstances_.TryReserve(freeInstances_.Size() + 1) ||
        !free_.TryReserve(free_.Size() + parts.Size() + 1)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const Usage& held = usages_[usage];
    if (held.lease.IsValid()) {
        auto duplicated = assets_->DuplicateLease(held.lease);
        if (!duplicated) {
            return Out::Failure(duplicated.Error());
        }

        state.original.lease = Move(duplicated.Value());
    }

    // 얻은 J 원형 사용 자리를 거꾸로 되돌린다(새 자리는 비우고 채운 lease는 뺀다).
    auto releaseClaims = [&]() noexcept {
        for (usize index = claims.Size(); index > 0; --index) {
            const SplitUsageClaim& undo = claims[index - 1];
            if (undo.filledLease) {
                usages_[undo.slot].lease = AssetLease{};
            }

            if (undo.created) {
                Release(undo.slot, 0);
            }
        }
    };
    for (const PrefabSplitPart& part : parts) {
        const AssetId asset = part.record->asset;
        const uint32* existing = index_.Find(asset.value);
        SplitUsageClaim next;
        next.created = existing == nullptr;
        next.filledLease =
            existing != nullptr && part.lease.IsValid() && !usages_[*existing].lease.IsValid();
        auto acquired = Acquire(asset, part.lease.IsValid() ? &part.lease : nullptr);
        if (!acquired) {
            releaseClaims();
            return Out::Failure(acquired.Error());
        }

        next.slot = acquired.Value();
        (void)claims.TryPushBack(next);
    }

    // J 항목 자리를 InsertInstance와 같은 규칙으로 미리 정한다(빈 자리 목록 끝부터, 다 쓰면 표 끝).
    const usize freeCount = freeInstances_.Size();
    for (usize index = 0; index < parts.Size(); ++index) {
        const uint32 target = index < freeCount
                                  ? freeInstances_[freeCount - 1 - index]
                                  : static_cast<uint32>(instances_.Size() + (index - freeCount));
        (void)targets.TryPushBack(target);
        for (const ObjectHandle actor : parts[index].record->actors) {
            (void)retags.TryPushBack(ActorLedgerRetag{actor, claims[index].slot + 1, target + 1});
            (void)undoRetags.TryPushBack(ActorLedgerRetag{actor, usage + 1, id.slot});
        }
    }

    // --- World 바꾸기(장부 칸 → 영속 목록 — 뒤가 실패하면 앞을 되돌린다) ---
    if (!retags.IsEmpty()) {
        if (auto retagged = world_->RetagActorLedgers(retags.View()); !retagged) {
            releaseClaims();
            return Out::Failure(retagged.Error());
        }
    }

    if (!bodyActors.IsEmpty()) {
        if (auto moved = world_->MoveActorsToList(bodyActors, ActorAdoptList::Placed); !moved) {
            if (!undoRetags.IsEmpty() && !world_->RetagActorLedgers(undoRetags.View())) {
                platform::Fatal("Prefab instance split could not undo its actor ledger retag");
            }

            releaseClaims();
            return Out::Failure(moved.Error());
        }
    }

    // --- 표 확정(실패하지 않는다 — 용량을 미리 잡았다) ---
    for (usize index = 0; index < parts.Size(); ++index) {
        const uint32 live = parts[index].record->liveActors;
        auto inserted = InsertInstance(Move(parts[index].record));
        if (!inserted || inserted.Value() != targets[index]) {
            platform::Fatal("Prefab instance split could not place a remaining instance");
        }

        usages_[claims[index].slot].live += live;
        (void)state.parts.TryPushBack(
            PrefabInstanceId{inserted.Value() + 1, instances_[inserted.Value()].generation});
    }

    Release(usage, static_cast<uint32>(liveOrder.Size()));
    record.actors.Clear();
    for (const ObjectHandle actor : liveOrder) {
        (void)record.actors.TryPushBack(actor);
    }

    record.liveActors = static_cast<uint32>(liveOrder.Size());
    InstanceSlot& entry = instances_[slot];
    (void)instanceIndex_.Erase(entry.record->key);
    state.original.record = Move(entry.record);
    ++entry.generation;
    (void)freeInstances_.TryPushBack(slot);
    return Out::Success(Move(state));
}

Result<void> PrefabWorld::CheckUnsplitInstance(const PrefabSplitState& state) const noexcept {
    return CheckUnsplit(state, nullptr, nullptr);
}

Result<void> PrefabWorld::CheckUnsplit(const PrefabSplitState& state, Array<uint32>* partUsages,
                                       usize* retagCount) const noexcept {
    using Out = Result<void>;
    const UniquePtr<PrefabInstanceRecord>& original = state.original.record;
    if (original.Get() == nullptr || original->actors.IsEmpty() ||
        original->liveActors != original->actors.Size()) {
        Log::Error(LogPrefabInstanceSplit,
                   "Prefab instance split cannot be undone: the split state holds no instance");
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto contract = [&](const char* what) noexcept {
        Log::Error(LogPrefabInstanceSplit,
                   "Prefab instance {Instance} split cannot be undone: {What}",
                   original->instanceGuid, StringView(what));
        return Out::Failure(ErrorCode::InvalidArgument);
    };
    if (instanceIndex_.Find(original->key) != nullptr) {
        return Out::Failure(ErrorCode::AlreadyExists);
    }

    // --- 검사: J 항목이 살아 있고 그 Actor가 나눌 때와 같다, J ∪ 본문 = 원래 Actor ---
    HashSet<ObjectHandle> originalActors(allocator_);
    HashSet<ObjectHandle> seen(allocator_);
    if (!originalActors.Reserve(original->actors.Size()) ||
        !seen.Reserve(original->actors.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    for (const ObjectHandle actor : original->actors) {
        (void)originalActors.Add(actor);
    }

    auto take = [&](ObjectHandle actor) noexcept -> bool {
        if (!originalActors.Contains(actor)) {
            return false;
        }

        auto added = seen.Add(actor);
        return added && added.Value() == InsertOutcome::Inserted;
    };
    // 본문 Actor는 살아 있고 장부 밖이어야 한다(실행 중 생성 목록으로 되옮기기가 장부 칸을 다시
    // 단다 — 여기서 걸러 World 바꾸기가 중간에 실패하지 않게 한다).
    for (const ObjectHandle actor : state.bodyActors) {
        if (!take(actor)) {
            return contract("a body actor is not an actor of the split instance");
        }

        if (!world_->GetActorLevel(actor) || world_->IsPendingDestroy(actor)) {
            return contract("a body actor is gone");
        }

        if (world_->GetActorLedgerEntry(actor) != 0) {
            return contract("a body actor joined another instance");
        }
    }

    usize actors = 0;
    for (const PrefabInstanceId part : state.parts) {
        const PrefabInstanceRecord* next = FindInstance(part);
        if (next == nullptr) {
            return contract("a remaining instance is gone");
        }

        if (next->liveActors != next->actors.Size()) {
            return contract("a remaining instance lost actors");
        }

        const uint32* nextUsage = index_.Find(next->asset.value);
        if (nextUsage == nullptr) {
            return contract("a remaining instance has no ledger entry for its prefab");
        }

        for (const ObjectHandle actor : next->actors) {
            if (world_->GetActorLedgerInstance(actor) != part.slot ||
                world_->GetActorLedgerEntry(actor) != *nextUsage + 1 || !take(actor)) {
                return contract("a remaining instance actor differs from the split");
            }
        }

        if (partUsages != nullptr) {
            (void)partUsages->TryPushBack(*nextUsage);
        }

        actors += next->actors.Size();
    }

    if (seen.Count() != original->actors.Size()) {
        return contract("the remaining instances and body actors do not cover the instance");
    }

    if (retagCount != nullptr) {
        *retagCount = actors;
    }

    return Out::Success();
}

Result<PrefabInstanceId> PrefabWorld::UnsplitInstance(PrefabSplitState& state) noexcept {
    using Out = Result<PrefabInstanceId>;
    // J 원형 사용 자리는 검사에서 한 번 정해 두고 되돌리기·확정 둘 다 쓴다.
    Array<uint32> partUsages(allocator_);
    if (!partUsages.TryReserve(state.parts.Size())) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    usize retagCount = 0;
    if (auto checked = CheckUnsplit(state, &partUsages, &retagCount); !checked) {
        return Out::Failure(checked.Error());
    }

    UniquePtr<PrefabInstanceRecord>& original = state.original.record;

    // --- 용량: 원래 항목 자리·색인·장부 칸 목록 ---
    if (instances_.Size() >= NumericLimits<uint32>::Max() - 1) {
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    Array<ActorLedgerRetag> retags(allocator_);
    Array<ActorLedgerRetag> undoRetags(allocator_);
    if (!retags.TryReserve(retagCount) || !undoRetags.TryReserve(retagCount) ||
        !instances_.TryReserve(instances_.Size() + 1) ||
        !instanceIndex_.Reserve(instanceIndex_.Count() + 1) ||
        !freeInstances_.TryReserve(freeInstances_.Size() + state.parts.Size()) ||
        !free_.TryReserve(free_.Size() + state.parts.Size() + 1)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    const uint32* existing = index_.Find(original->asset.value);
    const bool created = existing == nullptr;
    const bool filledLease = existing != nullptr && state.original.lease.IsValid() &&
                             !usages_[*existing].lease.IsValid();
    auto usage =
        Acquire(original->asset, state.original.lease.IsValid() ? &state.original.lease : nullptr);
    if (!usage) {
        return Out::Failure(usage.Error());
    }

    auto releaseUsage = [&]() noexcept {
        if (filledLease) {
            usages_[usage.Value()].lease = AssetLease{};
        }

        if (created) {
            Release(usage.Value(), 0);
        }
    };
    const uint32 target = !freeInstances_.IsEmpty() ? freeInstances_[freeInstances_.Size() - 1]
                                                    : static_cast<uint32>(instances_.Size());
    for (usize index = 0; index < state.parts.Size(); ++index) {
        const PrefabInstanceId part = state.parts[index];
        const PrefabInstanceRecord& next = *instances_[part.slot - 1].record;
        for (const ObjectHandle actor : next.actors) {
            (void)retags.TryPushBack(ActorLedgerRetag{actor, usage.Value() + 1, target + 1});
            (void)undoRetags.TryPushBack(ActorLedgerRetag{actor, partUsages[index] + 1, part.slot});
        }
    }

    // --- World 바꾸기 ---
    if (!retags.IsEmpty()) {
        if (auto retagged = world_->RetagActorLedgers(retags.View()); !retagged) {
            releaseUsage();
            return Out::Failure(retagged.Error());
        }
    }

    if (!state.bodyActors.IsEmpty()) {
        if (auto moved = world_->MoveActorsToList(state.bodyActors.View(), ActorAdoptList::Spawned,
                                                  usage.Value() + 1, target + 1);
            !moved) {
            if (!undoRetags.IsEmpty() && !world_->RetagActorLedgers(undoRetags.View())) {
                platform::Fatal("Prefab instance unsplit could not undo its actor ledger retag");
            }

            releaseUsage();
            return Out::Failure(moved.Error());
        }
    }

    // --- 표 확정(실패하지 않는다 — 원래 항목을 먼저 넣어 미리 정한 자리를 쓴다) ---
    const uint32 live = original->liveActors;
    auto inserted = InsertInstance(Move(original));
    if (!inserted || inserted.Value() != target) {
        platform::Fatal("Prefab instance unsplit could not place the instance back");
    }

    usages_[usage.Value()].live += live;
    // J를 뒤에서부터 지워 빈 자리 목록 순서를 나누기 전으로 되돌린다(Level 목록 안 본문 Actor의
    // 자리는 실행 중 생성 목록 끝이라 원래 자리와 다를 수 있다).
    for (usize index = state.parts.Size(); index > 0; --index) {
        const uint32 partSlot = state.parts[index - 1].slot - 1;
        Release(partUsages[index - 1], instances_[partSlot].record->liveActors);
        DropInstance(partSlot);
    }

    state.original.lease = AssetLease{};
    state.bodyActors.Clear();
    state.parts.Clear();
    return Out::Success(PrefabInstanceId{target + 1, instances_[target].generation});
}

} // namespace rocks
