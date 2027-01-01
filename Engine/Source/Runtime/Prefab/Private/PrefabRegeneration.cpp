#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabSpawn.h>
#include <World/World.h>

// 재생성 handle listener다(Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md 32.79절 c6b-D2·D3): 스크립트
// hot reload가 Actor·component를 새 객체로 다시 만들 때 추적 인스턴스 항목의 World 장부 밖 handle을
// 옮기고, 새 revision이 지운 노드(옮겨지지 않았는데 끝난 객체)의 override를 고아로 남긴다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabRegeneration{"Prefab"};

// 오름차순 values에 value가 있는지다.
bool SortedContains(Span<const uint32> values, uint32 value) noexcept {
    usize low = 0;
    usize high = values.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (values[middle] < value) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < values.Size() && values[low] == value;
}

// 오름차순·중복 없는 values에 value를 넣는다(이미 있으면 그대로).
Result<void> SortedInsertIndex(Array<uint32>& values, uint32 value) noexcept {
    usize low = 0;
    usize high = values.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (values[middle] < value) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < values.Size() && values[low] == value) {
        return Result<void>::Success();
    }

    return values.TryInsert(value, low);
}

// (kind, entry) 순·중복 없는 refs에 ref를 넣는다. 넣었으면 inserted를 올린다.
Result<void> SortedInsertEntry(Array<PrefabOverrideEntryRef>& refs, PrefabOverrideEntryRef ref,
                               uint32& inserted) noexcept {
    usize low = 0;
    usize high = refs.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (refs[middle] < ref) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < refs.Size() && refs[low] == ref) {
        return Result<void>::Success();
    }

    if (auto added = refs.TryInsert(ref, low); !added) {
        return added;
    }

    ++inserted;
    return Result<void>::Success();
}

} // namespace

uint32 PrefabWorld::OnRegenerationRemap(void* owner, ActorRegenerationRemap remap,
                                        void* user) noexcept {
    auto* prefabs = static_cast<PrefabWorld*>(owner);
    uint32 changed = 0;
    for (InstanceSlot& slot : prefabs->instances_) {
        if (slot.record.Get() != nullptr) {
            changed += prefabs->RemapInstance(*slot.record, remap, user);
        }
    }

    return changed;
}

uint32 PrefabWorld::RemapInstance(PrefabInstanceRecord& record, ActorRegenerationRemap remap,
                                  void* user) noexcept {
    uint32 changed = 0;
    // 옮겨지지 않았는데 끝난 handle은 null로 두고 참을 돌려준다(32.79절 c6b-D2).
    const auto move = [&](ObjectHandle& handle) noexcept {
        if (handle.IsNull()) {
            return false;
        }

        const ObjectHandle fresh = remap(user, handle);
        if (!(fresh == handle)) {
            handle = fresh;
            ++changed;
            return false;
        }

        if (!world_->IsEndedForRegeneration(handle)) {
            return false;
        }

        handle = ObjectHandle{};
        return true;
    };

    // 잃은 노드 목록은 handle을 다 옮긴 뒤에 남긴다(할당 실패여도 handle은 맞게 둔다).
    bool failed = false;
    Array<uint32> lostArchetype(allocator_);
    Array<uint32> lostAdded(allocator_);
    for (usize index = 0; index < record.nodes.Size(); ++index) {
        if (move(record.nodes[index]) && !lostArchetype.TryPushBack(static_cast<uint32>(index))) {
            failed = true;
        }
    }

    for (usize index = 0; index < record.added.Size(); ++index) {
        if (move(record.added[index].handle) &&
            !lostAdded.TryPushBack(static_cast<uint32>(index))) {
            failed = true;
        }
    }

    // 잃은 Actor는 인스턴스 Actor 목록에서 뺀다(장부 release가 liveActors를 줄인다 — 32.75절).
    for (usize index = 0; index < record.actors.Size();) {
        if (move(record.actors[index])) {
            static_cast<void>(record.actors.TryRemoveAt(index)); // 줄이기는 할당하지 않는다
            continue;
        }

        ++index;
    }

    if (move(record.attachParent)) {
        Log::Warning(LogPrefabRegeneration,
                     "Prefab {Prefab} instance {Instance} lost its attach parent in a script "
                     "regeneration; its origin is now relative to the level",
                     record.asset.value, record.instanceGuid);
    }

    KeepLostNodes(record, lostArchetype.View(), lostAdded.View(), failed);
    return changed;
}

void PrefabWorld::KeepLostNodes(PrefabInstanceRecord& record, Span<const uint32> archetypeNodes,
                                Span<const uint32> addedNodes, bool incomplete) noexcept {
    if (archetypeNodes.IsEmpty() && addedNodes.IsEmpty() && !incomplete) {
        return;
    }

    // 잃은 노드를 가리키는 override를 고아로 남긴다(32.79절 c6b-D3 — 수집이 옛 주소째 옮긴다).
    bool failed = incomplete;
    uint32 orphaned = 0;
    for (const uint32 node : archetypeNodes) {
        failed = failed || !SortedInsertIndex(record.lostNodes, node);
    }

    for (const uint32 node : addedNodes) {
        failed = failed ||
                 !SortedInsertEntry(record.unapplied,
                                    PrefabOverrideEntryRef{PrefabOverrideEntryKind::Added, node},
                                    orphaned);
    }

    const PrefabOverrideSet& set = record.overrides;
    const auto targetsLost = [&](uint32 address) noexcept {
        if (address == 0 || address > set.addresses.Size()) {
            return false;
        }

        if (address > set.archetypeNodes) {
            return SortedContains(addedNodes, address - set.archetypeNodes - 1);
        }

        // 원형에 없는 주소는 spawn이 이미 고아로 남겼다.
        const PrefabNodeAddress& target = set.addresses[address - 1];
        auto node = record.archetype->FindNode(target.instancePath.View(), target.node);
        return node && SortedContains(archetypeNodes, node.Value());
    };

    for (usize index = 0; index < set.values.Size(); ++index) {
        if (targetsLost(set.values[index].address)) {
            failed =
                failed || !SortedInsertEntry(record.unapplied,
                                             PrefabOverrideEntryRef{PrefabOverrideEntryKind::Value,
                                                                    static_cast<uint32>(index)},
                                             orphaned);
        }
    }

    for (usize index = 0; index < set.keys.Size(); ++index) {
        if (targetsLost(set.keys[index].address)) {
            failed =
                failed || !SortedInsertEntry(record.unapplied,
                                             PrefabOverrideEntryRef{PrefabOverrideEntryKind::Key,
                                                                    static_cast<uint32>(index)},
                                             orphaned);
        }
    }

    if (failed) {
        // 고아 override를 조용히 잃지 않는다 — 수집이 이 인스턴스를 거부한다(32.79절 c6b-D3).
        record.unappliedIncomplete = true;
        Log::Error(LogPrefabRegeneration,
                   "Prefab {Prefab} instance {Instance} could not record the overrides of nodes "
                   "lost in a script regeneration (out of memory); collecting its overrides is "
                   "refused until it is spawned again",
                   record.asset.value, record.instanceGuid);
        return;
    }

    Log::Warning(LogPrefabRegeneration,
                 "Prefab {Prefab} instance {Instance} lost {Nodes} nodes in a script regeneration; "
                 "{Entries} overrides on them are kept unapplied (PrefabOverrideOrphaned)",
                 record.asset.value, record.instanceGuid,
                 static_cast<uint32>(archetypeNodes.Size() + addedNodes.Size()), orphaned);
}

} // namespace rocks
