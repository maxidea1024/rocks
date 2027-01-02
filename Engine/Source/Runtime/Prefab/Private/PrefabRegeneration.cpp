#include "PrefabOverrideMigrate.h"
#include "PrefabVanishedArchetype.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectRegistry.h>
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

// 원형마다 정리한 결과를 기억한다. 바꿀 것이 없으면 원형 그대로이고, 실패했으면 null이다.
class VanishedArchetypes {
public:
    using Archetype = SharedPtr<const PrefabArchetype>;

    VanishedArchetypes(Allocator& allocator, TypeRegistry& types, NamePool* names) noexcept
        : allocator_(allocator), types_(types), names_(names), known_(allocator) {
    }

    Result<Archetype> Refresh(const Archetype& source) noexcept {
        for (const Entry& entry : known_) {
            if (entry.source.Get() == source.Get()) {
                return Result<Archetype>::Success(entry.fresh);
            }
        }

        Entry made;
        made.source = source;
        if (auto fresh = Make(source); fresh) {
            made.fresh = Move(fresh.Value());
        } else {
            Log::Error(LogPrefabRegeneration,
                       "Prefab {Prefab} could not drop the class subobjects its classes no longer "
                       "declare ({Error}); its instances cannot be saved until the level is opened "
                       "again",
                       source->Asset().value, ErrorCodeName(fresh.Error()));
        }

        Archetype result = made.fresh;
        if (!known_.TryPushBack(Move(made))) {
            return Result<Archetype>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<Archetype>::Success(Move(result));
    }

private:
    struct Entry {
        Archetype source;
        Archetype fresh;
    };

    Result<Archetype> Make(const Archetype& source) noexcept {
        // 층 원형이면 층 재료도 같은 규칙으로 바꾼다(층 재료는 층 원형이 아니다).
        Archetype base = source->LayeredBase();
        Array<PrefabLayeredNested> layered(allocator_);
        bool changed = false;
        const auto refreshLayer = [&](Archetype& layer) noexcept -> Result<void> {
            if (layer.Get() == nullptr) {
                return Result<void>::Success();
            }

            auto fresh = Refresh(layer);
            if (!fresh || fresh.Value().Get() == nullptr) {
                return Result<void>::Failure(fresh ? ErrorCode::InvalidArgument : fresh.Error());
            }

            changed = changed || fresh.Value().Get() != layer.Get();
            layer = Move(fresh.Value());
            return Result<void>::Success();
        };
        if (auto done = refreshLayer(base); !done) {
            return Result<Archetype>::Failure(done.Error());
        }

        if (!layered.TryAppend(source->LayeredNested())) {
            return Result<Archetype>::Failure(ErrorCode::OutOfMemory);
        }

        for (PrefabLayeredNested& nested : layered) {
            if (auto done = refreshLayer(nested.archetype); !done) {
                return Result<Archetype>::Failure(done.Error());
            }
        }

        auto vanished = HasVanishedPrefabNodes(types_, *source);
        if (!vanished) {
            return Result<Archetype>::Failure(vanished.Error());
        }

        if (!changed && !vanished.Value()) {
            return Result<Archetype>::Success(source);
        }

        return RefreshVanishedPrefabArchetype(allocator_, types_, names_, source, base,
                                              layered.View(), nullptr);
    }

    Allocator& allocator_;
    TypeRegistry& types_;
    NamePool* names_ = nullptr;
    Array<Entry> known_;
};

// archetype에서 address 번호(set의 원형 노드 주소)가 가리키는 노드다(없으면 노드 수).
uint32 NodeOfAddress(const PrefabArchetype& archetype, const PrefabOverrideSet& set,
                     uint32 address) noexcept {
    if (address == 0 || address > set.archetypeNodes || address > set.addresses.Size()) {
        return archetype.NodeCount();
    }

    const PrefabNodeAddress& target = set.addresses[address - 1];
    auto node = archetype.FindNode(target.instancePath.View(), target.node);
    return node ? node.Value() : archetype.NodeCount();
}

} // namespace

uint32 PrefabWorld::OnRegenerationRemap(void* owner, ActorRegenerationRemap remap,
                                        void* user) noexcept {
    auto* prefabs = static_cast<PrefabWorld*>(owner);
    uint32 changed = 0;
    prefabs->regenerated_ = true;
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

uint32 PrefabWorld::RefreshVanishedInstances() noexcept {
    if (!regenerated_) {
        return 0;
    }

    regenerated_ = false;
    if (configuration_ != ClassDefaultsConfiguration::Editor) {
        return 0;
    }

    ObjectRegistry& registry = world_->Objects();
    VanishedArchetypes archetypes(allocator_, registry.Types(), registry.Names());
    uint32 changed = 0;
    for (InstanceSlot& slot : instances_) {
        if (slot.record.Get() == nullptr || slot.record->archetype.Get() == nullptr) {
            continue;
        }

        PrefabInstanceRecord& record = *slot.record;
        auto fresh = archetypes.Refresh(record.archetype);
        // 정리하지 못한 원형은 이미 알렸다.
        if (fresh &&
            (fresh.Value().Get() == nullptr || fresh.Value().Get() == record.archetype.Get())) {
            continue;
        }

        const Result<void> adopted = fresh ? AdoptRefreshedArchetype(record, fresh.Value())
                                           : Result<void>::Failure(fresh.Error());
        if (!adopted) {
            Log::Error(LogPrefabRegeneration,
                       "Prefab {Prefab} instance {Instance} still refers to class subobjects its "
                       "classes no longer declare ({Error}); it cannot be saved until the level is "
                       "opened again",
                       record.asset.value, record.instanceGuid, ErrorCodeName(adopted.Error()));
            continue;
        }

        ++changed;
    }

    return changed;
}

Result<void>
PrefabWorld::AdoptRefreshedArchetype(PrefabInstanceRecord& record,
                                     const SharedPtr<const PrefabArchetype>& fresh) noexcept {
    const PrefabArchetype& before = *record.archetype;
    const PrefabArchetype& after = *fresh;
    const auto outOfMemory = []() noexcept {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    };
    Array<ObjectHandle> nodes(allocator_);
    Array<uint32> lost(allocator_);
    Array<uint8> kept(allocator_);
    if (!nodes.TryResize(after.NodeCount()) || !kept.TryResize(before.NodeCount())) {
        return outOfMemory();
    }

    for (uint8& mark : kept) {
        mark = 0;
    }

    ObjectRegistry& registry = world_->Objects();
    const ObjectAccessContext access = world_->Access();
    for (uint32 node = 0; node < after.NodeCount(); ++node) {
        const Span<const Guid> path = after.Paths()[after.NodePaths()[node]].path.View();
        nodes[node] = ObjectHandle{};
        bool missing = false;
        if (auto found = before.FindNode(path, after.NodeInfo()[node].node); found) {
            nodes[node] = record.nodes[found.Value()];
            kept[found.Value()] = 1;
            missing = SortedContains(record.lostNodes.View(), found.Value());
        } else {
            // 클래스에 새로 생긴 부분이다. 재생성이 만든 것을 소유자에서 찾는다. 없으면 잃은 노드로
            // 두어 수집이 사용자가 지운 것으로 적지 않게 한다.
            const PrefabArchetypeNodeType type = after.NodeType(node);
            const ObjectHandle owner =
                type.type == TypeId{} && type.owner < node ? nodes[type.owner] : ObjectHandle{};
            if (!owner.IsNull()) {
                DeclaredSubobjectValue parts[MaxClassSubobjects];
                auto read = registry.ReadDeclaredSubobjects(access, owner, parts);
                for (usize index = 0; read && index < read.Value(); ++index) {
                    if (parts[index].id == type.subobject) {
                        nodes[node] = parts[index].object;
                    }
                }
            }

            missing = nodes[node].IsNull();
        }

        if (missing && !lost.TryPushBack(node)) {
            return outOfMemory();
        }
    }

    Array<PrefabOverrideEntryRef> unapplied(allocator_);
    if (!unapplied.TryAppend(record.unapplied.View())) {
        return outOfMemory();
    }

    const PrefabOverrideSet& set = record.overrides;
    const auto isGone = [&](uint32 address) noexcept {
        const uint32 node = NodeOfAddress(before, set, address);
        return node < before.NodeCount() && kept[node] == 0;
    };
    const auto isReplacedRoot = [&](uint32 address) noexcept {
        const PrefabNodeAddress& target = set.addresses[address - 1];
        for (const PrefabReplacedRoot& row : after.ReplacedRoots()) {
            auto from = before.FindNode(row.from);
            if (from && from.Value() == NodeOfAddress(before, set, address) &&
                row.from.node == target.node) {
                return true;
            }
        }

        return false;
    };
    uint32 added = 0;
    const auto keepEntry = [&](PrefabOverrideEntryKind kind, usize entry) noexcept {
        return SortedInsertEntry(unapplied,
                                 PrefabOverrideEntryRef{kind, static_cast<uint32>(entry)}, added)
            .IsOk();
    };
    for (usize index = 0; index < set.values.Size(); ++index) {
        const PrefabValueOverride& value = set.values[index];
        if (!isGone(value.address)) {
            continue;
        }

        if (!prefab_override_apply::IsRootPlacementPath(value.path.View()) ||
            !isReplacedRoot(value.address)) {
            if (!keepEntry(PrefabOverrideEntryKind::Value, index)) {
                return outOfMemory();
            }

            continue;
        }

        // 살아 있는 새 root가 그 자리를 이어받았다. 수집이 새 root의 값으로 적는다.
        const PrefabOverrideEntryRef moved{PrefabOverrideEntryKind::Value,
                                           static_cast<uint32>(index)};
        for (usize at = 0; at < unapplied.Size(); ++at) {
            if (unapplied[at] == moved) {
                (void)unapplied.TryRemoveAt(at); // 줄이기는 할당하지 않는다
                break;
            }
        }
    }

    for (usize index = 0; index < set.keys.Size(); ++index) {
        if (isGone(set.keys[index].address) && !keepEntry(PrefabOverrideEntryKind::Key, index)) {
            return outOfMemory();
        }
    }

    // 사라진 것을 지운 항목은 옮길 것이 없다. 수집도 삭제 항목은 옮기지 않는다.
    record.nodes = Move(nodes);
    record.lostNodes = Move(lost);
    record.unapplied = Move(unapplied);
    record.archetype = fresh;
    return Result<void>::Success();
}

} // namespace rocks
