#include "PrefabOverrideCarry.h"
#include "PrefabOverrideOrder.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Object/TypeRegistry.h>
#include <Prefab/PrefabAlias.h>
#include <ObjectSerialization/ObjectRecord.h>

// 수집의 옮기기 부품이다(Docs/Design/Prefab/15-Pf7Propagation.ko.md 16.6절·16.15절 PF7a1b).
namespace rocks::prefab_editor_detail {

namespace {

constexpr LogCategory LogPrefabCarry{"Prefab"};

// 다시 쓰기를 믿을 수 없어 버리는 까닭이다(Error 로그의 {Error}).
constexpr const char* UnknownMembersReason = "unknown members";
constexpr const char* OlderVersionReason = "references inside an older schema version";
constexpr const char* UnregisteredTypeReason = "unregistered type";
constexpr const char* AmbiguousNumberReason = "numbers that may be node references";
constexpr const char* OpaqueValueReason = "values that cannot be walked";

constexpr uint32 RecordWire = static_cast<uint32>(WireType::Record);

// Prepare가 payload 번호로 표시하는 옛 원형 주소다(NeedNumber).
struct NeededAddresses {
    Array<uint8>& needed;
    uint32 archetypeNodes = 0;
};

// payload의 U32 번호가 옛 원형 주소일 수 있으면 표시한다(정수도 표시할 수 있다 — 16.17절).
Result<void> NeedNumber(uint32 value, void* user) noexcept {
    NeededAddresses& state = *static_cast<NeededAddresses*>(user);
    if (value <= state.archetypeNodes) {
        state.needed[value - 1] = 1;
    }

    return Result<void>::Success();
}

bool IsPrefix(Span<const Guid> prefix, Span<const Guid> path) noexcept {
    if (prefix.Size() > path.Size()) {
        return false;
    }

    for (usize index = 0; index < prefix.Size(); ++index) {
        if (!(prefix[index] == path[index])) {
            return false;
        }
    }

    return true;
}

bool PathsOverlap(Span<const Guid> left, Span<const Guid> right) noexcept {
    return IsPrefix(left, right) || IsPrefix(right, left);
}

// 주소 순으로 정렬한 items에서 address인 범위 [begin, end)다.
template <class T>
void AddressRange(Span<const T> items, uint32 address, usize& begin, usize& end) noexcept {
    usize low = 0;
    usize high = items.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (items[middle].address < address) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    begin = low;
    high = items.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (items[middle].address <= address) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    end = low;
}

const PrefabTypeVersion* FindRow(Span<const PrefabTypeVersion> rows, const Guid& type) noexcept {
    for (const PrefabTypeVersion& row : rows) {
        if (row.type == type) {
            return &row;
        }
    }

    return nullptr;
}

Result<void> ZeroFill(Array<uint8>& flags, usize count) noexcept {
    flags.Clear();
    if (auto sized = flags.TryResize(count); !sized) {
        return sized;
    }

    for (uint8& flag : flags) {
        flag = 0;
    }

    return Result<void>::Success();
}

Result<void> ZeroFill(Array<uint32>& numbers, usize count) noexcept {
    numbers.Clear();
    if (auto sized = numbers.TryResize(count); !sized) {
        return sized;
    }

    for (uint32& number : numbers) {
        number = 0;
    }

    return Result<void>::Success();
}

// 옮긴 항목이 쓰는 타입의 충돌 하나다(같은 타입을 평소 항목이 다른 버전으로 쓴다 — 규칙 6).
struct CarryConflict {
    Guid type;
    uint32 old = 0;
    uint32 current = 0;
    usize count = 0;
};

} // namespace

PrefabCarry::PrefabCarry(Allocator& allocator, TypeRegistry& types,
                         const PrefabArchetype& archetype, const PrefabCollectCarried& carried,
                         const Guid& instanceGuid) noexcept
    : allocator_(allocator), types_(types), archetype_(archetype), carried_(carried),
      instanceGuid_(instanceGuid), values_(allocator), keys_(allocator), added_(allocator),
      archetypeMap_(allocator), addedMap_(allocator), addedDropped_(allocator),
      addedParents_(allocator), addedRecords_(allocator), addedCleared_(allocator),
      candidates_(allocator), canonical_(allocator) {
}

Result<void> PrefabCarry::Prepare(PrefabOverrideSet& out) noexcept {
    if (carried_.entries.IsEmpty()) {
        return Result<void>::Success();
    }

    if (carried_.set == nullptr) {
        Log::Error(
            LogPrefabCarry,
            "Prefab {Prefab} instance {Instance} collect got carried entries without the set "
            "they index",
            archetype_.Asset().value, instanceGuid_);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 옛 집합은 spawn이 이미 검증했지만 호출자 입력이라 다시 본다(주소·부모 번호 범위를 믿는다).
    if (auto valid =
            ValidatePrefabOverrideSet(allocator_, *carried_.set, PrefabOverrideSource::Caller);
        !valid) {
        Log::Error(LogPrefabCarry,
                   "Prefab {Prefab} instance {Instance} collect got a malformed carried set",
                   archetype_.Asset().value, instanceGuid_);
        return valid;
    }

    // 원형에 별칭이 있으면 옛 주소를 원형 정규 주소로 바꾼 사본을 쓴다(Docs/Design/Prefab/
    // 23-Pf7eUnpack.ko.md 16.32.6절). 두 주소가 한 노드로 풀리면 뒤 주소(spawn이
    // PrefabAliasCollision으로 진단한 주소)의 항목은 옮기지 않는다(정규화가 Error 로그를 남긴다).
    Array<uint8> collided(allocator_);
    set_ = carried_.set;
    if (archetype_.HasAddressAliases()) {
        if (auto made = CanonicalizePrefabOverrideSet(archetype_, *carried_.set, canonical_,
                                                      nullptr, &collided);
            !made) {
            Log::Error(LogPrefabCarry,
                       "Prefab {Prefab} instance {Instance} collect could not canonicalize the "
                       "carried set: {Error}",
                       archetype_.Asset().value, instanceGuid_, ErrorCodeName(made.Error()));
            return made;
        }

        set_ = &canonical_;
    }

    const PrefabOverrideSet& old = *set_;
    if (auto zeroed = ZeroFill(values_, old.values.Size()); !zeroed) {
        return zeroed;
    }

    if (auto zeroed = ZeroFill(keys_, old.keys.Size()); !zeroed) {
        return zeroed;
    }

    if (auto zeroed = ZeroFill(added_, old.added.Size()); !zeroed) {
        return zeroed;
    }

    for (const PrefabOverrideEntryRef& entry : carried_.entries) {
        Array<uint8>* flags = nullptr;
        switch (entry.kind) {
        case PrefabOverrideEntryKind::Value:
            flags = &values_;
            break;
        case PrefabOverrideEntryKind::Key:
            flags = &keys_;
            break;
        case PrefabOverrideEntryKind::Added:
            flags = &added_;
            break;
        default:
            break;
        }

        if (flags == nullptr || entry.entry >= flags->Size()) {
            Log::Error(LogPrefabCarry,
                       "Prefab {Prefab} instance {Instance} collect got carried entry {Entry} of "
                       "kind {Kind} outside the carried set",
                       archetype_.Asset().value, instanceGuid_, entry.entry,
                       static_cast<uint32>(entry.kind));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (*flags)[entry.entry] = 1;
    }

    // 옮길 추가 노드를 주소로 둔 값·key는 표에 있는 것만 옮긴다(spawn 표는 만들지 않은 추가 노드의
    // 값·key를 늘 품는다 — 빠진 것은 RevertPrefabCarriedEntry가 뺀 것이다, 16.17절).
    const uint32 oldArchetype = old.archetypeNodes;

    // 옮길 항목이 주소·부모로 쓰는 옛 원형 주소다.
    Array<uint8> needed(allocator_);
    if (auto zeroed = ZeroFill(needed, oldArchetype); !zeroed) {
        return zeroed;
    }

    auto need = [&](uint32 address) noexcept {
        if (address != 0 && address <= oldArchetype) {
            needed[address - 1] = 1;
        }
    };
    for (usize index = 0; index < old.values.Size(); ++index) {
        if (values_[index] != 0) {
            need(old.values[index].address);
        }
    }

    for (usize index = 0; index < old.keys.Size(); ++index) {
        if (keys_[index] != 0) {
            need(old.keys[index].address);
        }
    }

    for (usize index = 0; index < old.added.Size(); ++index) {
        if (added_[index] != 0) {
            need(old.added[index].parent);
        }
    }

    // 옮길 값·추가 노드 payload가 참조로 가리킬 수 있는 주소도 넣는다 — 사라진 노드 둘이 함께
    // 돌아오면 그 참조가 이어진다(16.17절). 스키마 없이 U32를 모두 보므로 정수 값이 쓰이지 않는
    // 주소를 넣을 수 있다(무해 — 다음 수집이 뺀다). 손상은 여기서 넘기고 뒤 다시 쓰기가 같은
    // 손상으로 그 항목을 버린다(Error 로그).
    NeededAddresses numbers{needed, oldArchetype};
    auto scan = [&](uint32 wire, Span<const uint8> payload) noexcept -> Result<void> {
        auto scanned = ScanWireNumbers(allocator_, wire, payload, &NeedNumber, &numbers);
        return !scanned && scanned.Error() == ErrorCode::OutOfMemory
                   ? Result<void>::Failure(ErrorCode::OutOfMemory)
                   : Result<void>::Success();
    };
    for (usize index = 0; index < old.values.Size(); ++index) {
        if (values_[index] == 0) {
            continue;
        }

        if (auto scanned = scan(old.values[index].wireType, old.values[index].payload.View());
            !scanned) {
            return scanned;
        }
    }

    for (usize index = 0; index < old.added.Size(); ++index) {
        if (added_[index] == 0 || old.added[index].record.IsEmpty()) {
            continue;
        }

        if (auto scanned = scan(RecordWire, old.added[index].record.View()); !scanned) {
            return scanned;
        }
    }

    // 옛 원형 주소 → 지금 원형 노드 번호, 없고 쓰이면 원형 부분 끝에 넣은 번호.
    currentArchetypeNodes_ = static_cast<uint32>(out.addresses.Size());
    if (auto zeroed = ZeroFill(archetypeMap_, oldArchetype); !zeroed) {
        return zeroed;
    }

    for (uint32 index = 0; index < oldArchetype; ++index) {
        if (index < collided.Size() && collided[index] != 0) {
            continue;
        }

        auto found = FindArchetypeNode(old.addresses[index]);
        if (!found) {
            return Result<void>::Failure(found.Error());
        }

        if (found.Value() != 0) {
            archetypeMap_[index] = found.Value();
            continue;
        }

        // 빼는 층 안 주소는 넣지 않는다(0 — 사용자가 지운 대상, 16.18절). 집합 검증은 머리 G가
        // 없는 주소를 받지만, 남기면 같은 G를 다시 더할 때 그 주소가 새 층과 겹쳐 거부된다.
        if (needed[index] == 0 || UnderRemovedLayer(old.addresses[index])) {
            continue;
        }

        PrefabNodeAddress copy(out.addresses.GetAllocator());
        copy.node = old.addresses[index].node;
        if (!copy.instancePath.TryAppend(old.addresses[index].instancePath.View()) ||
            !out.addresses.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        archetypeMap_[index] = static_cast<uint32>(out.addresses.Size());
    }

    const usize addedCount = old.added.Size();
    if (auto zeroed = ZeroFill(addedMap_, addedCount); !zeroed) {
        return zeroed;
    }

    if (auto zeroed = ZeroFill(addedDropped_, addedCount); !zeroed) {
        return zeroed;
    }

    if (auto zeroed = ZeroFill(addedParents_, addedCount); !zeroed) {
        return zeroed;
    }

    if (auto zeroed = ZeroFill(addedCleared_, addedCount); !zeroed) {
        return zeroed;
    }

    addedRecords_.Clear();
    for (usize index = 0; index < addedCount; ++index) {
        if (!addedRecords_.TryPushBack(Array<uint8>(allocator_))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    active_ = true;
    return Result<void>::Success();
}

Result<uint32> PrefabCarry::FindArchetypeNode(const PrefabNodeAddress& address) const noexcept {
    auto found = archetype_.FindNode(address);
    if (found) {
        return Result<uint32>::Success(found.Value() + 1);
    }

    return found.Error() == ErrorCode::NotFound ? Result<uint32>::Success(0)
                                                : Result<uint32>::Failure(found.Error());
}

bool PrefabCarry::UnderRemovedLayer(const PrefabNodeAddress& address) const noexcept {
    if (address.instancePath.IsEmpty()) {
        return false;
    }

    for (const Guid& layer : carried_.removedLayers) {
        if (address.instancePath[0] == layer) {
            return true;
        }
    }

    return false;
}

uint32 PrefabCarry::MapNumber(uint32 old) const noexcept {
    const uint32 oldArchetype = set_->archetypeNodes;
    if (old == 0) {
        return 0;
    }

    return old <= oldArchetype ? archetypeMap_[old - 1] : addedMap_[old - oldArchetype - 1];
}

Guid PrefabCarry::OldNode(uint32 old) const noexcept {
    return set_->addresses[old - 1].node;
}

bool PrefabCarry::NumberAddedNodes(uint32 firstNumber) noexcept {
    const PrefabOverrideSet& old = *set_;
    uint32 next = firstNumber;
    for (usize index = 0; index < old.added.Size(); ++index) {
        if (added_[index] == 0) {
            continue;
        }

        if (addedDropped_[index] != 0) {
            addedMap_[index] = 0;
            continue;
        }

        const uint32 parent = old.added[index].parent;
        const uint32 mapped = MapNumber(parent);
        if (parent != 0 && mapped == 0) {
            const Guid node = OldNode(old.archetypeNodes + static_cast<uint32>(index) + 1);
            Log::Warning(LogPrefabCarry,
                         "Prefab {Prefab} instance {Instance} drops carried added node {Node}; its "
                         "parent is gone",
                         archetype_.Asset().value, instanceGuid_, node);
            addedDropped_[index] = 1;
            addedMap_[index] = 0;
            continue;
        }

        addedParents_[index] = mapped;
        addedMap_[index] = next++;
    }

    for (uint32 index = 0; index < old.archetypeNodes; ++index) {
        if (archetypeMap_[index] != index + 1) {
            return false;
        }
    }

    for (usize index = 0; index < old.added.Size(); ++index) {
        if (addedMap_[index] != old.archetypeNodes + index + 1) {
            return false;
        }
    }

    return true;
}

Result<uint32> PrefabCarry::Renumber(uint32 wire, void* user) noexcept {
    auto* self = static_cast<PrefabCarry*>(user);
    // payload 참조 번호는 집합 검증이 보지 않는다(spawn이 본다) — 범위 밖은 손상이다.
    if (wire > self->set_->addresses.Size()) {
        return Result<uint32>::Failure(ErrorCode::CorruptData);
    }

    const uint32 mapped = self->MapNumber(wire);
    if (mapped == 0) {
        ++self->cleared_;
    }

    return Result<uint32>::Success(mapped);
}

Result<void> PrefabCarry::NoteNumber(uint32 value, void* user) noexcept {
    auto* self = static_cast<PrefabCarry*>(user);
    // 옛 주소 수보다 큰 값은 참조일 수 없다(spawn이 거부한다) — 정수다.
    if (value <= self->set_->addresses.Size() && self->MapNumber(value) != value) {
        ++self->ambiguous_;
    }

    return Result<void>::Success();
}

Result<const char*> PrefabCarry::CheckBytes(uint32 wire, Span<const uint8> payload) noexcept {
    ambiguous_ = 0;
    auto scanned = ScanWireNumbers(allocator_, wire, payload, &PrefabCarry::NoteNumber, this);
    if (!scanned) {
        if (scanned.Error() == ErrorCode::OutOfMemory) {
            return Result<const char*>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<const char*>::Success(ErrorCodeName(scanned.Error()));
    }

    if (scanned.Value().opaque != 0) {
        return Result<const char*>::Success(OpaqueValueReason);
    }

    return Result<const char*>::Success(ambiguous_ != 0 ? AmbiguousNumberReason : nullptr);
}

Result<bool> PrefabCarry::RewriteAddedRecords(Array<PrefabOverrideIssue>& issues) noexcept {
    const PrefabOverrideSet& old = *set_;
    bool dropped = false;
    for (usize index = 0; index < old.added.Size(); ++index) {
        if (added_[index] == 0 || addedDropped_[index] != 0) {
            continue;
        }

        Array<uint8>& record = addedRecords_[index];
        record.Clear();
        if (!record.TryAppend(old.added[index].record.View())) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        addedCleared_[index] = 0;
        // NestedInstance는 Record가 없다(참조도 없다).
        if (record.IsEmpty()) {
            continue;
        }

        cleared_ = 0;
        auto rewritten =
            RewriteRecordReferences(allocator_, types_, Span<uint8>(record.Data(), record.Size()),
                                    &PrefabCarry::Renumber, this);
        if (!rewritten && rewritten.Error() == ErrorCode::OutOfMemory) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }

        const char* reason = !rewritten ? ErrorCodeName(rewritten.Error())
                             : rewritten.Value().unknownMembers != 0      ? UnknownMembersReason
                             : rewritten.Value().changedInMismatched != 0 ? OlderVersionReason
                                                                          : nullptr;
        const uint32 oldAddress = old.archetypeNodes + static_cast<uint32>(index) + 1;
        if (reason == nullptr) {
            addedCleared_[index] = cleared_ != 0 ? 1 : 0;
            continue;
        }

        // 스키마로 믿을 수 없으면(등록 해제 타입·모르는 멤버·옛 버전) wire만 본다 — 바뀔 번호가
        // 없으면 원본 byte 그대로 옮긴다(16.17절).
        auto plain = CheckBytes(RecordWire, old.added[index].record.View());
        if (!plain) {
            return Result<bool>::Failure(plain.Error());
        }

        if (plain.Value() == nullptr) {
            record.Clear();
            if (!record.TryAppend(old.added[index].record.View())) {
                return Result<bool>::Failure(ErrorCode::OutOfMemory);
            }

            continue;
        }

        reason = plain.Value();

        Log::Error(
            LogPrefabCarry,
            "Prefab {Prefab} instance {Instance} drops a carried entry whose node references "
            "cannot be renumbered ({Error})",
            archetype_.Asset().value, instanceGuid_, StringView(reason));
        if (auto added =
                AddIssue(issues, AssetDiagnosticCode::PrefabOverrideNeedsReview,
                         PrefabOverrideEntryKind::Added, PrefabOverrideBodyEntry, oldAddress, 0);
            !added) {
            return Result<bool>::Failure(added.Error());
        }

        addedDropped_[index] = 1;
        dropped = true;
    }

    return Result<bool>::Success(dropped);
}

Result<void> PrefabCarry::AddIssue(Array<PrefabOverrideIssue>& issues, AssetDiagnosticCode code,
                                   PrefabOverrideEntryKind kind, uint32 entry, uint32 old,
                                   uint32 address) const noexcept {
    PrefabOverrideIssue issue;
    issue.code = code;
    issue.kind = kind;
    issue.entry = entry;
    issue.node = OldNode(old);
    if (address != 0 && address <= currentArchetypeNodes_) {
        issue.path = archetype_.NodePaths()[address - 1];
    } else {
        // 원형에 없는 원형 주소는 경로 표지가 없다(고아), 추가 노드는 0이다(진단 관례).
        issue.path = old <= set_->archetypeNodes ? PrefabIssueNoPath : 0;
    }

    return issues.TryPushBack(issue) ? Result<void>::Success()
                                     : Result<void>::Failure(ErrorCode::OutOfMemory);
}

Result<void> PrefabCarry::ResolveTypes(uint32 old, uint32 address, Span<const Guid> path,
                                       const PrefabOverrideSet& out, const PrefabCarryNodes& nodes,
                                       TypeLease& scratch, const TypeLease*& lease) noexcept {
    const PrefabOverrideSet& set = *set_;
    candidates_.Clear();
    lease = nullptr;
    // 지금 원형 노드·평소 추가 노드는 그 노드 타입이다.
    if (address <= currentArchetypeNodes_) {
        lease = &nodes.archetypeTypes[address - 1];
    } else if (address > out.archetypeNodes && address <= out.archetypeNodes + normalAdded_) {
        const TypeLease& added = nodes.addedTypes[address - out.archetypeNodes - 1];
        lease = added.IsValid() ? &added : nullptr;
    }

    if (lease != nullptr) {
        return candidates_.TryPushBack(lease->Schema().id)
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 옮긴 Object 추가 노드는 그 타입이다.
    if (old > set.archetypeNodes &&
        set.added[old - set.archetypeNodes - 1].kind == PrefabAddedNodeKind::Object) {
        const Guid type = set.added[old - set.archetypeNodes - 1].type;
        if (!candidates_.TryPushBack(type)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto acquired = types_.Acquire(type);
        if (acquired) {
            scratch = Move(acquired.Value());
            lease = &scratch;
            return Result<void>::Success();
        }

        return acquired.Error() == ErrorCode::NotFound ? Result<void>::Success()
                                                       : Result<void>::Failure(acquired.Error());
    }

    // 원형에 없는 원형 주소·옮긴 선언 subobject는 옛 행 가운데 path[0] 필드를 가진 등록
    // 타입이다(필드 ID는 전역 유일 — 어느 타입이든 경로 풀이는 같다). 없으면 등록되지 않은 행 타입
    // 전부다.
    usize unregistered = 0;
    for (const PrefabTypeVersion& row : set.typeVersions) {
        auto acquired = types_.Acquire(row.type);
        if (!acquired) {
            if (acquired.Error() != ErrorCode::NotFound) {
                return Result<void>::Failure(acquired.Error());
            }

            ++unregistered;
            continue;
        }

        if (acquired.Value().FieldIndex(path[0]) == TypeLease::NoField) {
            continue;
        }

        if (!candidates_.TryPushBack(row.type)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (lease == nullptr) {
            scratch = Move(acquired.Value());
            lease = &scratch;
        }
    }

    if (!candidates_.IsEmpty() || unregistered == 0) {
        return Result<void>::Success();
    }

    for (const PrefabTypeVersion& row : set.typeVersions) {
        auto acquired = types_.Acquire(row.type);
        if (!acquired && acquired.Error() == ErrorCode::NotFound &&
            !candidates_.TryPushBack(row.type)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabCarry::Merge(PrefabOverrideSet& out, const PrefabCarryNodes& nodes,
                                Array<PrefabOverrideIssue>& issues) noexcept {
    if (!active_) {
        return Result<void>::Success();
    }

    const PrefabOverrideSet& old = *set_;
    Allocator& setAllocator = out.addresses.GetAllocator();
    normalAdded_ = static_cast<uint32>(out.added.Size());

    // 1. 옛 추가 노드 → NodeGuid가 같은 평소 추가 노드(평소가 이긴다 — 규칙 4).
    HashMap<Guid, uint32> normal(allocator_);
    for (uint32 index = 0; index < normalAdded_; ++index) {
        if (!normal.Insert(out.addresses[out.archetypeNodes + index].node,
                           out.archetypeNodes + index + 1)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (usize index = 0; index < old.added.Size(); ++index) {
        const uint32* found =
            normal.Find(OldNode(old.archetypeNodes + static_cast<uint32>(index) + 1));
        addedMap_[index] = found != nullptr ? *found : 0;
        if (found != nullptr) {
            added_[index] = 0;
        }

        // 지금 원형에 같은 주소의 노드가 있으면(Apply로 원형에 들어간 NodeGuid인데 타입·Outer가
        // 달라 흡수하지 못한 고아 — Docs/Design/Prefab 16.29.8절) 둘이 한 주소를 쓸 수 없다. 옮기지
        // 않고 크게 알린다(자손은 부모가 없어 함께 빠진다).
        if (added_[index] != 0) {
            const uint32 oldAddress = old.archetypeNodes + static_cast<uint32>(index) + 1;
            auto clash = FindArchetypeNode(old.addresses[oldAddress - 1]);
            if (!clash) {
                return Result<void>::Failure(clash.Error());
            }

            if (clash.Value() != 0) {
                Log::Error(LogPrefabCarry,
                           "Prefab {Prefab} instance {Instance} drops carried added node {Node}; "
                           "the archetype now has a different node with the same id",
                           archetype_.Asset().value, instanceGuid_, OldNode(oldAddress));
                addedDropped_[index] = 1;
                if (auto added = AddIssue(issues, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                                          PrefabOverrideEntryKind::Added, PrefabOverrideBodyEntry,
                                          oldAddress, clash.Value());
                    !added) {
                    return added;
                }
            }
        }

        // 빼는 층 G 자신(옮긴 NestedInstance 항목)은 버린다 — 남기면 다음 집합의 층 목록이 spawn
        // 원형과 어긋난다(16.22절). 사용자가 지운 대상이라 로그 없이 뺀다.
        if (added_[index] != 0 && old.added[index].kind == PrefabAddedNodeKind::NestedInstance) {
            const Guid node = OldNode(old.archetypeNodes + static_cast<uint32>(index) + 1);
            for (const Guid& layer : carried_.removedLayers) {
                if (node == layer) {
                    addedDropped_[index] = 1;
                }
            }
        }
    }

    // 2. 옮긴 추가 노드 번호를 매기고 Record 참조를 다시 쓴다. 버린 노드가 생기면 번호가 바뀌므로
    // 다시 매긴다(한 번에 하나 이상 줄어 끝난다).
    const uint32 firstNumber = static_cast<uint32>(out.addresses.Size()) + 1;
    for (;;) {
        identity_ = NumberAddedNodes(firstNumber);
        if (identity_) {
            break;
        }

        auto dropped = RewriteAddedRecords(issues);
        if (!dropped) {
            return Result<void>::Failure(dropped.Error());
        }

        if (!dropped.Value()) {
            break;
        }
    }

    // 3. 옮긴 추가 노드를 추가 부분 끝에 둔다.
    for (usize index = 0; index < old.added.Size(); ++index) {
        if (added_[index] == 0 || addedDropped_[index] != 0) {
            continue;
        }

        const PrefabAddedNode& source = old.added[index];
        const uint32 oldAddress = old.archetypeNodes + static_cast<uint32>(index) + 1;
        PrefabAddedNode copy(setAllocator);
        copy.kind = source.kind;
        copy.parent = addedParents_[index];
        copy.subobject = source.subobject;
        copy.type = source.type;
        copy.name = source.name;
        copy.schemaVersion = source.schemaVersion;
        copy.transform = source.transform;
        const Span<const uint8> record =
            identity_ ? source.record.View() : addedRecords_[index].View();
        PrefabNodeAddress address(setAllocator);
        address.node = OldNode(oldAddress);
        if (!copy.record.TryAppend(record) || !copy.prefab.TryAssign(source.prefab) ||
            !out.added.TryPushBack(Move(copy)) || !out.addresses.TryPushBack(Move(address))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (addedCleared_[index] != 0) {
            if (auto added = AddIssue(issues, AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                                      PrefabOverrideEntryKind::Added,
                                      static_cast<uint32>(out.added.Size() - 1), oldAddress, 0);
                !added) {
                return added;
            }
        }
    }

    // 4. 옮긴 값·key다. 평소 항목은 정렬돼 있다(주소 범위를 이진 탐색).
    Array<PrefabValueOverride> values(setAllocator);
    Array<PrefabKeyOverride> keys(setAllocator);
    Array<PrefabTypeVersion> rows(allocator_);
    Array<CarryConflict> conflicts(allocator_);
    TypeLease scratch;

    // 대상이 사라졌거나(사용자가 지움) 지운 원형 노드면 버린다(Warning — 목적 달성). 버린 옮긴 추가
    // 노드(부모가 사라짐·다시 쓸 수 없음)의 항목은 그 노드를 버릴 때 로그를 남겼으므로 조용히 뺀다.
    // 스크립트 재생성이 잃은 노드는 지운 것이 아니라 옮긴다(ScriptRuntime 32장 32.79절 c6b-D4).
    auto target = [&](uint32 oldAddress) noexcept -> uint32 {
        if (oldAddress > old.archetypeNodes &&
            addedDropped_[oldAddress - old.archetypeNodes - 1] != 0) {
            return 0;
        }

        const uint32 address = MapNumber(oldAddress);
        const bool lost = address != 0 && address <= currentArchetypeNodes_ &&
                          address <= nodes.lost.Size() && nodes.lost[address - 1] != 0;
        if (address == 0 ||
            (address <= currentArchetypeNodes_ && nodes.alive[address - 1] == 0 && !lost)) {
            Log::Warning(LogPrefabCarry,
                         "Prefab {Prefab} instance {Instance} drops a carried entry; its node "
                         "{Node} is gone",
                         archetype_.Asset().value, instanceGuid_, OldNode(oldAddress));
            return 0;
        }

        return address;
    };

    // 평소 값·key와 사슬이 겹치는지다(key는 같은 사슬이면 같은 key만 겹친다).
    auto overlaps = [&](uint32 address, Span<const Guid> path,
                        const PrefabKeyOverride* key) noexcept {
        usize begin = 0;
        usize end = 0;
        AddressRange<PrefabValueOverride>(out.values.View(), address, begin, end);
        for (usize index = begin; index < end; ++index) {
            if (PathsOverlap(out.values[index].path.View(), path)) {
                return true;
            }
        }

        AddressRange<PrefabKeyOverride>(out.keys.View(), address, begin, end);
        for (usize index = begin; index < end; ++index) {
            const PrefabKeyOverride& normalKey = out.keys[index];
            if (!PathsOverlap(normalKey.path.View(), path)) {
                continue;
            }

            if (key == nullptr || normalKey.path.Size() != path.Size()) {
                return true;
            }

            if (normalKey.keyKind == key->keyKind &&
                prefab_editor_detail::OverrideSameBytes(normalKey.key.View(), key->key.View())) {
                return true;
            }
        }

        return false;
    };

    // 타입 후보 가운데 평소 행과 버전이 다른 것이 있으면 충돌로 센다.
    auto conflicted = [&]() noexcept -> Result<bool> {
        bool found = false;
        for (const Guid& type : candidates_) {
            const PrefabTypeVersion* oldRow = FindRow(old.typeVersions.View(), type);
            const PrefabTypeVersion* current = FindRow(out.typeVersions.View(), type);
            if (oldRow == nullptr || current == nullptr || oldRow->version == current->version) {
                continue;
            }

            found = true;
            CarryConflict* entry = nullptr;
            for (CarryConflict& conflict : conflicts) {
                entry = conflict.type == type ? &conflict : entry;
            }

            if (entry == nullptr) {
                if (!conflicts.TryPushBack(
                        CarryConflict{type, oldRow->version, current->version})) {
                    return Result<bool>::Failure(ErrorCode::OutOfMemory);
                }

                entry = &conflicts[conflicts.Size() - 1];
            }

            ++entry->count;
        }

        return Result<bool>::Success(found);
    };

    // 남긴 항목의 타입 행(옛 행 — 평소 행이 없을 때만)을 더한다.
    auto keepRows = [&]() noexcept -> Result<void> {
        for (const Guid& type : candidates_) {
            const PrefabTypeVersion* oldRow = FindRow(old.typeVersions.View(), type);
            if (oldRow == nullptr || FindRow(out.typeVersions.View(), type) != nullptr ||
                FindRow(rows.View(), type) != nullptr) {
                continue;
            }

            if (!rows.TryPushBack(*oldRow)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    };

    auto dropReview = [&](PrefabOverrideEntryKind kind, uint32 oldAddress, uint32 address,
                          const char* reason) noexcept -> Result<void> {
        if (reason != nullptr) {
            Log::Error(LogPrefabCarry,
                       "Prefab {Prefab} instance {Instance} drops a carried entry whose node "
                       "references cannot be renumbered ({Error})",
                       archetype_.Asset().value, instanceGuid_, StringView(reason));
        }

        return AddIssue(issues, AssetDiagnosticCode::PrefabOverrideNeedsReview, kind,
                        PrefabOverrideBodyEntry, oldAddress, address);
    };

    for (usize index = 0; index < old.values.Size(); ++index) {
        if (values_[index] == 0) {
            continue;
        }

        const PrefabValueOverride& source = old.values[index];
        const uint32 address = target(source.address);
        if (address == 0 || overlaps(address, source.path.View(), nullptr)) {
            continue;
        }

        const TypeLease* lease = nullptr;
        if (auto resolved = ResolveTypes(source.address, address, source.path.View(), out, nodes,
                                         scratch, lease);
            !resolved) {
            return resolved;
        }

        auto conflict = conflicted();
        if (!conflict) {
            return Result<void>::Failure(conflict.Error());
        }

        if (conflict.Value()) {
            if (auto dropped =
                    dropReview(PrefabOverrideEntryKind::Value, source.address, address, nullptr);
                !dropped) {
                return dropped;
            }

            continue;
        }

        PrefabValueOverride copy(setAllocator);
        copy.address = address;
        copy.wireType = source.wireType;
        if (!copy.path.TryAppend(source.path.View()) ||
            !copy.payload.TryAppend(source.payload.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        cleared_ = 0;
        if (!identity_) {
            const char* reason = nullptr;
            if (lease == nullptr) {
                reason = UnregisteredTypeReason;
            } else {
                auto rewritten = RewriteUnitReferences(
                    allocator_, types_, *lease, copy.path.View(), ReferenceUnitSlot::Whole,
                    copy.wireType, Span<uint8>(copy.payload.Data(), copy.payload.Size()),
                    &PrefabCarry::Renumber, this);
                if (!rewritten && rewritten.Error() == ErrorCode::OutOfMemory) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }

                // 단위 payload에는 버전이 없다 — 단위 타입의 옛 행이 지금 버전과 다르면 그 자리에서
                // 바꾼 참조를 믿지 않는다(16.6절).
                const PrefabTypeVersion* row = FindRow(old.typeVersions.View(), lease->Schema().id);
                const bool mismatched = row == nullptr || row->version != lease->Schema().version;
                reason = !rewritten                              ? ErrorCodeName(rewritten.Error())
                         : rewritten.Value().unknownMembers != 0 ? UnknownMembersReason
                         : mismatched && rewritten.Value().changed != 0 ? OlderVersionReason
                                                                        : nullptr;
            }

            // 스키마로 믿을 수 없으면(사라진 필드·형식 불일치·등록 해제 타입·옛 버전) wire만 본다 —
            // 바뀔 번호가 없으면 원본 byte 그대로 옮긴다(16.17절).
            if (reason != nullptr) {
                auto plain = CheckBytes(source.wireType, source.payload.View());
                if (!plain) {
                    return Result<void>::Failure(plain.Error());
                }

                reason = plain.Value();
                cleared_ = 0;
                copy.payload.Clear();
                if (!copy.payload.TryAppend(source.payload.View())) {
                    return Result<void>::Failure(ErrorCode::OutOfMemory);
                }
            }

            if (reason != nullptr) {
                if (auto dropped =
                        dropReview(PrefabOverrideEntryKind::Value, source.address, address, reason);
                    !dropped) {
                    return dropped;
                }

                continue;
            }
        }

        if (cleared_ != 0) {
            if (auto added = AddIssue(issues, AssetDiagnosticCode::PrefabReferenceToRemovedNode,
                                      PrefabOverrideEntryKind::Value, PrefabOverrideBodyEntry,
                                      source.address, address);
                !added) {
                return added;
            }
        }

        if (auto kept = keepRows(); !kept) {
            return kept;
        }

        if (!values.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // key 항목 값은 참조를 담지 않는다(IsPrefabKeyedMapValueKind — 16.6절) — byte 그대로 옮긴다.
    for (usize index = 0; index < old.keys.Size(); ++index) {
        if (keys_[index] == 0) {
            continue;
        }

        const PrefabKeyOverride& source = old.keys[index];
        const uint32 address = target(source.address);
        if (address == 0 || overlaps(address, source.path.View(), &source)) {
            continue;
        }

        const TypeLease* lease = nullptr;
        if (auto resolved = ResolveTypes(source.address, address, source.path.View(), out, nodes,
                                         scratch, lease);
            !resolved) {
            return resolved;
        }

        auto conflict = conflicted();
        if (!conflict) {
            return Result<void>::Failure(conflict.Error());
        }

        if (conflict.Value()) {
            if (auto dropped =
                    dropReview(PrefabOverrideEntryKind::Key, source.address, address, nullptr);
                !dropped) {
                return dropped;
            }

            continue;
        }

        PrefabKeyOverride copy(setAllocator);
        copy.address = address;
        copy.keyKind = source.keyKind;
        copy.removed = source.removed;
        copy.valueWireType = source.valueWireType;
        if (!copy.path.TryAppend(source.path.View()) || !copy.key.TryAppend(source.key.View()) ||
            !copy.value.TryAppend(source.value.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto kept = keepRows(); !kept) {
            return kept;
        }

        if (!keys.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const CarryConflict& conflict : conflicts) {
        Log::Error(LogPrefabCarry,
                   "Prefab {Prefab} instance {Instance} drops {Count} carried entries of type "
                   "{Type} at version {Old}; current entries use version {New}",
                   archetype_.Asset().value, instanceGuid_, conflict.count, conflict.type,
                   conflict.old, conflict.current);
    }

    for (PrefabValueOverride& value : values) {
        if (!out.values.TryPushBack(Move(value))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (PrefabKeyOverride& key : keys) {
        if (!out.keys.TryPushBack(Move(key))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return out.typeVersions.TryAppend(rows.View()) ? Result<void>::Success()
                                                   : Result<void>::Failure(ErrorCode::OutOfMemory);
}

} // namespace rocks::prefab_editor_detail
