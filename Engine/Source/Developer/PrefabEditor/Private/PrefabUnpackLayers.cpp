#include "PrefabUnpackLayers.h"

#include "PrefabApplyFinish.h"
#include "PrefabOverrideEntityRemap.h"
#include "PrefabOverrideRenumber.h"

#include <Base/Compiler.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabOverrideMerge.h>
#include <PrefabEditor/PrefabUnpack.h>
#include <World/Actor.generated.h>
#include <World/EntityRemap.h>

// 레벨 한 층 풀기의 J 만들기다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.8절 B2–B7).
namespace rocks::prefab_editor_detail {

namespace {

constexpr LogCategory LogPrefabUnpackLayers{"Prefab.Unpack"};
// 노드를 찾지 못한 표지다.
constexpr uint32 UnpackLayerNoNode = NumericLimits<uint32>::Max();

// 오름차순 목록 sorted에 value가 있는지다(잃은 노드 — Docs/Design/ScriptRuntime/28-EI6-Plan.ko.md
// 32.81절 c6c2-D1).
bool UnpackLayerSortedHas(Span<const uint32> sorted, uint32 value) noexcept {
    usize low = 0;
    usize high = sorted.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (sorted[middle] < value) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < sorted.Size() && sorted[low] == value;
}

// entries(추적 항목 unapplied)에 (kind, entry)가 있는지다(c6c2-D2).
bool UnpackLayerHasEntry(Span<const PrefabOverrideEntryRef> entries, PrefabOverrideEntryKind kind,
                         usize entry) noexcept {
    for (const PrefabOverrideEntryRef& ref : entries) {
        if (ref.kind == kind && ref.entry == entry) {
            return true;
        }
    }

    return false;
}

template <class T>
Result<T> UnpackLayerFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset,
                          AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
    if (failure != nullptr && failure->error == ErrorCode::None) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
    }

    return Result<T>::Failure(error);
}

// 집합 칸의 층 귀속이다.
enum class UnpackCell : uint8 {
    // 층 L 밖(본문·다른 층)이다.
    Other,
    // 층 L 칸이다(J로 옮긴다).
    Mine,
    // 층 L 칸이지만 쌓는 층 원형·acc 추가 노드로 풀리지 않는 고아다(항목을 버린다).
    Lost,
    // 층 L을 만든 NestedInstance 추가 노드 자신이다(J가 된다 — 남기지 않는다).
    Self
};

// 경로 path에서 머리 head를 뗀 나머지다(머리가 다르면 그대로).
Span<const Guid> UnpackStripHead(Span<const Guid> path, const Guid& head) noexcept {
    if (!path.IsEmpty() && path[0] == head) {
        return Span<const Guid>(path.Data() + 1, path.Size() - 1);
    }

    return path;
}

bool UnpackSkipped(Span<const PrefabOverrideEntryRef> skip, PrefabOverrideEntryKind kind,
                   usize entry) noexcept {
    const PrefabOverrideEntryRef ref{kind, static_cast<uint32>(entry)};
    usize low = 0;
    usize high = skip.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (skip[middle] < ref) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < skip.Size() && skip[low] == ref;
}

// 집합 Σ 하나에서 층 L 몫 S를 뽑는다(16.33.8절 B3 — Apply 목표 옮기기와 같은 번호·값 부품).
struct UnpackExtractInput {
    // I 원형 A와 그 노드 타입, A 노드마다 층 머리(본문은 빈 Guid)다.
    const PrefabArchetype* instance = nullptr;
    const PrefabNodeTypeTable* instanceTypes = nullptr;
    Span<const Guid> nodeLayers{};
    // A로 정규화한 Σ와 버릴 항목(I unapplied — (kind, entry) 순)이다.
    const PrefabOverrideSet* set = nullptr;
    Span<const PrefabOverrideEntryRef> skip{};
    Guid layer;
    // 쌓는 층 원형 layer(acc)와 acc다.
    const PrefabArchetype* stack = nullptr;
    const PrefabOverrideSet* acc = nullptr;
    // Entity 대응표(from GuidLess 순)다.
    Span<const EntityRemap> entities{};
    // 로그의 I 원형이다.
    AssetId asset{};
};

class UnpackLayerExtractor {
public:
    UnpackLayerExtractor(Allocator& allocator, TypeRegistry& types, const UnpackExtractInput& input,
                         PrefabOverrideSet& out) noexcept
        : allocator_(allocator), types_(types), input_(input), set_(*input.set), out_(out),
          cells_(allocator), nodeOf_(allocator), addedTypes_(allocator), accAdded_(allocator),
          keepValues_(allocator), keepKeys_(allocator), keepAdded_(allocator),
          keepRemoved_(allocator), keepAddresses_(allocator), addedRefs_(allocator),
          addedRefStart_(allocator), refs_(allocator), map_(allocator), usedTypes_(allocator) {
    }

    // dropped에 버린 항목 수(잃은 칸의 항목·남지 않는 부모 아래 추가 노드)를 더한다.
    Result<void> Run(uint32& dropped, AssetDiagnostic* failure) noexcept;

private:
    Result<void> Classify() noexcept;
    Result<void> ReadTypes() noexcept;
    const TypeLease* TypeOf(uint32 address) const noexcept;
    Result<void> CollectRefs(const TypeLease* lease, Span<const Guid> unitPath, uint32 wireType,
                             Span<const uint8> payload, bool record) noexcept;
    static Result<void> OnSlot(const ReferenceSlotInfo& slot, void* user) noexcept;
    // refs가 J 밖 칸(다른 층·본문·L NestedInstance 자신)을 가리키는가. 잃은 칸·남기지 않는 추가
    // 노드를 가리키는 참조는 J 밖이 아니다(번호 다시 쓰기가 null로 쓴다 — spawn이 이미 null로 둔
    // 값이다).
    Result<bool> ExternalRefs(Span<const uint32> refs) const noexcept;
    bool AddedKept(uint32 address) const noexcept;
    // 참조 대상 칸 address가 J 집합에 남는가(남지 않으면 번호 0 = null).
    bool RefKept(uint32 address) const noexcept;
    Result<void> Decide(uint32& dropped, AssetDiagnostic* failure) noexcept;
    Result<void> External(AssetDiagnostic* failure) noexcept;
    Result<void> MarkAddresses() noexcept;
    Result<void> EmitAddresses() noexcept;
    Result<void> EmitEntries(AssetDiagnostic* failure) noexcept;
    Result<void> NoteType(const TypeLease* lease) noexcept;
    Result<void> NeedsReview(uint32 address, AssetDiagnostic* failure) noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    const UnpackExtractInput& input_;
    const PrefabOverrideSet& set_;
    PrefabOverrideSet& out_;
    Array<UnpackCell> cells_;
    // 원형 칸마다 A 노드 번호다(없으면 UnpackLayerNoNode).
    Array<uint32> nodeOf_;
    Array<TypeLease> addedTypes_;
    HashSet<Guid> accAdded_;
    Array<uint8> keepValues_;
    Array<uint8> keepKeys_;
    Array<uint8> keepAdded_;
    Array<uint8> keepRemoved_;
    Array<uint8> keepAddresses_;
    // 추가 노드 record마다 참조 번호다(addedRefStart_[i] .. addedRefStart_[i + 1]).
    Array<uint32> addedRefs_;
    Array<uint32> addedRefStart_;
    Array<uint32> refs_;
    // Σ 주소 번호 - 1 → S 주소 번호(남기지 않으면 0)다.
    Array<uint32> map_;
    Array<Guid> usedTypes_;
};

Result<void> UnpackLayerExtractor::Classify() noexcept {
    const PrefabArchetype& instance = *input_.instance;
    const PrefabArchetype& stack = *input_.stack;
    const Guid layer = input_.layer;
    if (!cells_.TryResize(set_.addresses.Size()) || !nodeOf_.TryResize(set_.archetypeNodes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const PrefabOverrideSet& acc = *input_.acc;
    if (auto reserved = accAdded_.Reserve(acc.added.Size()); !reserved) {
        return reserved;
    }

    for (usize index = acc.archetypeNodes; index < acc.addresses.Size(); ++index) {
        if (auto added = accAdded_.Add(acc.addresses[index].node); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (usize index = 0; index < set_.archetypeNodes; ++index) {
        const PrefabNodeAddress& address = set_.addresses[index];
        auto found = instance.FindNode(address);
        if (!found && found.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(found.Error());
        }

        nodeOf_[index] = found ? found.Value() : UnpackLayerNoNode;
        const Span<const Guid> path = address.instancePath.View();
        const Guid head = found            ? input_.nodeLayers[found.Value()]
                          : path.IsEmpty() ? Guid{}
                                           : path[0];
        if (head != layer) {
            cells_[index] = UnpackCell::Other;
            continue;
        }

        // 쌓는 층 원형의 주소다(경로 머리 L을 떼고, 빈 경로 variant 추가 노드는 그대로).
        const Span<const Guid> stripped = UnpackStripHead(path, layer);
        auto inStack = stack.FindNode(stripped, address.node);
        if (!inStack && inStack.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(inStack.Error());
        }

        const bool resolved = inStack || (stripped.IsEmpty() && accAdded_.Contains(address.node));
        cells_[index] = resolved ? UnpackCell::Mine : UnpackCell::Lost;
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        const PrefabAddedNode& node = set_.added[index];
        const usize at = set_.archetypeNodes + index;
        if (node.kind == PrefabAddedNodeKind::NestedInstance) {
            cells_[at] = set_.addresses[at].node == layer ? UnpackCell::Self : UnpackCell::Other;
            continue;
        }

        if (node.parent == 0 || node.parent > at) {
            cells_[at] = UnpackCell::Other;
            continue;
        }

        const UnpackCell parent = cells_[node.parent - 1];
        cells_[at] = parent == UnpackCell::Self ? UnpackCell::Other : parent;
    }

    return Result<void>::Success();
}

const TypeLease* UnpackLayerExtractor::TypeOf(uint32 address) const noexcept {
    if (address == 0 || address > set_.addresses.Size()) {
        return nullptr;
    }

    if (address <= set_.archetypeNodes) {
        const uint32 node = nodeOf_[address - 1];
        if (node == UnpackLayerNoNode) {
            return nullptr;
        }

        const TypeLease& lease = input_.instanceTypes->Type(node);
        return lease.IsValid() ? &lease : nullptr;
    }

    const TypeLease& lease = addedTypes_[address - set_.archetypeNodes - 1];
    return lease.IsValid() ? &lease : nullptr;
}

Result<void> UnpackLayerExtractor::ReadTypes() noexcept {
    if (!addedTypes_.TryResize(set_.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        const PrefabAddedNode& node = set_.added[index];
        auto lease = AcquirePrefabAddedNodeType(types_, node,
                                                node.parent != 0 ? TypeOf(node.parent) : nullptr);
        if (!lease) {
            Log::Error(LogPrefabUnpackLayers,
                       "Prefab {Prefab} unpack: added node {Node} type is not usable: {Error}",
                       input_.asset.value, set_.addresses[set_.archetypeNodes + index].node,
                       ErrorCodeName(lease.Error()));
            return Result<void>::Failure(lease.Error());
        }

        addedTypes_[index] = Move(lease.Value());
    }

    return Result<void>::Success();
}

Result<void> UnpackLayerExtractor::OnSlot(const ReferenceSlotInfo& slot, void* user) noexcept {
    auto& self = *static_cast<UnpackLayerExtractor*>(user);
    return self.refs_.TryPushBack(slot.number);
}

Result<void> UnpackLayerExtractor::CollectRefs(const TypeLease* lease, Span<const Guid> unitPath,
                                               uint32 wireType, Span<const uint8> payload,
                                               bool record) noexcept {
    refs_.Clear();
    if (payload.IsEmpty()) {
        return Result<void>::Success();
    }

    Result<ReferenceRewriteResult> visited =
        record ? VisitRecordReferenceSlots(allocator_, types_, payload, &OnSlot, this)
        : lease != nullptr
            ? VisitUnitReferenceSlots(allocator_, types_, *lease, unitPath,
                                      ReferenceUnitSlot::Whole, wireType, payload, &OnSlot, this)
            : Result<ReferenceRewriteResult>::Failure(ErrorCode::NotFound);
    if (!visited) {
        if (visited.Error() == ErrorCode::OutOfMemory) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 스키마로 걸을 수 없다 — 번호 다시 쓰기가 wire로 훑어 바뀔 번호가 있으면 검토로 거부한다.
        refs_.Clear();
    }

    return Result<void>::Success();
}

bool UnpackLayerExtractor::AddedKept(uint32 address) const noexcept {
    return address > set_.archetypeNodes && address <= set_.addresses.Size() &&
           keepAdded_[address - set_.archetypeNodes - 1] != 0;
}

Result<bool> UnpackLayerExtractor::ExternalRefs(Span<const uint32> refs) const noexcept {
    for (const uint32 number : refs) {
        if (number == 0 || number > set_.addresses.Size()) {
            return Result<bool>::Failure(ErrorCode::CorruptData);
        }

        const UnpackCell cell = cells_[number - 1];
        if (cell == UnpackCell::Other || cell == UnpackCell::Self) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

bool UnpackLayerExtractor::RefKept(uint32 address) const noexcept {
    return cells_[address - 1] == UnpackCell::Mine &&
           (address <= set_.archetypeNodes || AddedKept(address));
}

Result<void> UnpackLayerExtractor::External(AssetDiagnostic* failure) noexcept {
    Log::Error(LogPrefabUnpackLayers,
               "Prefab {Prefab} instance cannot be unpacked one level: an override of nested "
               "layer {Layer} holds an object reference outside that layer; unpack it Completely",
               input_.asset.value, input_.layer);
    return UnpackLayerFail<void>(failure, ErrorCode::InvalidArgument, input_.asset,
                                 AssetDiagnosticCode::PrefabExternalReference);
}

Result<void> UnpackLayerExtractor::Decide(uint32& dropped, AssetDiagnostic* failure) noexcept {
    if (!keepValues_.TryResize(set_.values.Size()) || !keepKeys_.TryResize(set_.keys.Size()) ||
        !keepAdded_.TryResize(set_.added.Size()) || !keepRemoved_.TryResize(set_.removed.Size()) ||
        !addedRefStart_.TryResize(set_.added.Size() + 1)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const Span<const PrefabOverrideEntryRef> skip = input_.skip;
    // --- 추가 노드: 모양(부모가 남는 칸)으로 먼저 정하고 참조를 모은다 ---
    addedRefs_.Clear();
    for (usize index = 0; index < set_.added.Size(); ++index) {
        const PrefabAddedNode& node = set_.added[index];
        const uint32 address = static_cast<uint32>(set_.archetypeNodes + index + 1);
        const UnpackCell cell = cells_[address - 1];
        keepAdded_[index] = 0;
        addedRefStart_[index] = static_cast<uint32>(addedRefs_.Size());
        if ((cell != UnpackCell::Mine && cell != UnpackCell::Lost) ||
            UnpackSkipped(skip, PrefabOverrideEntryKind::Added, index)) {
            continue;
        }

        const bool parentKept =
            node.parent != 0 &&
            (node.parent <= set_.archetypeNodes ? cells_[node.parent - 1] == UnpackCell::Mine
                                                : AddedKept(node.parent));
        if (cell != UnpackCell::Mine || !parentKept) {
            ++dropped;
            continue;
        }

        if (auto collected = CollectRefs(nullptr, {}, 0, node.record.View(), true); !collected) {
            return collected;
        }

        auto external = ExternalRefs(refs_.View());
        if (!external) {
            return Result<void>::Failure(external.Error());
        }

        if (external.Value()) {
            return External(failure);
        }

        if (!addedRefs_.TryAppend(refs_.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        keepAdded_[index] = 1;
    }

    addedRefStart_[set_.added.Size()] = static_cast<uint32>(addedRefs_.Size());
    // --- 값·key·지우기 ---
    auto entryCell = [&](uint32 address) noexcept {
        const UnpackCell cell = cells_[address - 1];
        if (cell == UnpackCell::Mine && address > set_.archetypeNodes && !AddedKept(address)) {
            return UnpackCell::Lost;
        }

        return cell;
    };
    for (usize index = 0; index < set_.values.Size(); ++index) {
        const PrefabValueOverride& value = set_.values[index];
        keepValues_[index] = 0;
        const UnpackCell cell = entryCell(value.address);
        if ((cell != UnpackCell::Mine && cell != UnpackCell::Lost) ||
            UnpackSkipped(skip, PrefabOverrideEntryKind::Value, index)) {
            continue;
        }

        if (cell == UnpackCell::Lost) {
            ++dropped;
            continue;
        }

        if (auto collected = CollectRefs(TypeOf(value.address), value.path.View(), value.wireType,
                                         value.payload.View(), false);
            !collected) {
            return collected;
        }

        auto external = ExternalRefs(refs_.View());
        if (!external) {
            return Result<void>::Failure(external.Error());
        }

        if (external.Value()) {
            return External(failure);
        }

        keepValues_[index] = 1;
    }

    for (usize index = 0; index < set_.keys.Size(); ++index) {
        keepKeys_[index] = 0;
        const UnpackCell cell = entryCell(set_.keys[index].address);
        if ((cell != UnpackCell::Mine && cell != UnpackCell::Lost) ||
            UnpackSkipped(skip, PrefabOverrideEntryKind::Key, index)) {
            continue;
        }

        if (cell == UnpackCell::Lost) {
            ++dropped;
            continue;
        }

        keepKeys_[index] = 1;
    }

    for (usize index = 0; index < set_.removed.Size(); ++index) {
        keepRemoved_[index] = 0;
        const uint32 address = set_.removed[index];
        if (address == 0 || address > set_.archetypeNodes) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        const UnpackCell cell = cells_[address - 1];
        if ((cell != UnpackCell::Mine && cell != UnpackCell::Lost) ||
            UnpackSkipped(skip, PrefabOverrideEntryKind::Removed, index)) {
            continue;
        }

        if (cell == UnpackCell::Lost) {
            ++dropped;
            continue;
        }

        keepRemoved_[index] = 1;
    }

    return Result<void>::Success();
}

Result<void> UnpackLayerExtractor::MarkAddresses() noexcept {
    if (!keepAddresses_.TryResize(set_.addresses.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& keep : keepAddresses_) {
        keep = 0;
    }

    for (usize index = 0; index < set_.values.Size(); ++index) {
        if (keepValues_[index] == 0) {
            continue;
        }

        const PrefabValueOverride& value = set_.values[index];
        keepAddresses_[value.address - 1] = 1;
        if (auto collected = CollectRefs(TypeOf(value.address), value.path.View(), value.wireType,
                                         value.payload.View(), false);
            !collected) {
            return collected;
        }

        for (const uint32 number : refs_) {
            if (RefKept(number)) {
                keepAddresses_[number - 1] = 1;
            }
        }
    }

    for (usize index = 0; index < set_.keys.Size(); ++index) {
        if (keepKeys_[index] != 0) {
            keepAddresses_[set_.keys[index].address - 1] = 1;
        }
    }

    for (usize index = 0; index < set_.removed.Size(); ++index) {
        if (keepRemoved_[index] != 0) {
            keepAddresses_[set_.removed[index] - 1] = 1;
        }
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        if (keepAdded_[index] == 0) {
            continue;
        }

        keepAddresses_[set_.archetypeNodes + index] = 1;
        keepAddresses_[set_.added[index].parent - 1] = 1;
        for (uint32 at = addedRefStart_[index]; at < addedRefStart_[index + 1]; ++at) {
            if (RefKept(addedRefs_[at])) {
                keepAddresses_[addedRefs_[at] - 1] = 1;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> UnpackLayerExtractor::EmitAddresses() noexcept {
    ClearPrefabOverrideSet(out_);
    if (!map_.TryResize(set_.addresses.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < set_.addresses.Size(); ++index) {
        map_[index] = 0;
        if (keepAddresses_[index] == 0) {
            continue;
        }

        // 원형 칸은 경로 머리 L을 떼고(빈 경로 variant 추가 노드는 그대로), 추가 칸은 그대로다.
        const PrefabNodeAddress& source = set_.addresses[index];
        const Span<const Guid> path =
            index < set_.archetypeNodes ? UnpackStripHead(source.instancePath.View(), input_.layer)
                                        : source.instancePath.View();
        PrefabNodeAddress address(out_.addresses.GetAllocator());
        address.node = source.node;
        if (!address.instancePath.TryAppend(path) || !out_.addresses.TryPushBack(Move(address))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        map_[index] = static_cast<uint32>(out_.addresses.Size());
        if (index < set_.archetypeNodes) {
            out_.archetypeNodes = static_cast<uint32>(out_.addresses.Size());
        }
    }

    return Result<void>::Success();
}

Result<void> UnpackLayerExtractor::NoteType(const TypeLease* lease) noexcept {
    if (lease == nullptr) {
        return Result<void>::Success();
    }

    const Guid type = lease->Schema().id;
    for (const Guid& seen : usedTypes_) {
        if (seen == type) {
            return Result<void>::Success();
        }
    }

    return usedTypes_.TryPushBack(type);
}

Result<void> UnpackLayerExtractor::NeedsReview(uint32 address, AssetDiagnostic* failure) noexcept {
    Log::Error(LogPrefabUnpackLayers,
               "Prefab {Prefab} unpack: references in an override of node {Node} cannot be "
               "renumbered for nested layer {Layer}; re-save the prefab first",
               input_.asset.value, set_.addresses[address - 1].node, input_.layer);
    return UnpackLayerFail<void>(failure, ErrorCode::InvalidArgument, input_.asset,
                                 AssetDiagnosticCode::PrefabOverrideNeedsReview);
}

Result<void> UnpackLayerExtractor::EmitEntries(AssetDiagnostic* failure) noexcept {
    Allocator& setAllocator = out_.values.GetAllocator();
    for (usize index = 0; index < set_.values.Size(); ++index) {
        if (keepValues_[index] == 0) {
            continue;
        }

        const PrefabValueOverride& value = set_.values[index];
        PrefabValueOverride copy(setAllocator);
        copy.address = map_[value.address - 1];
        copy.wireType = value.wireType;
        if (!copy.path.TryAppend(value.path.View()) ||
            !copy.payload.TryAppend(value.payload.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const TypeLease* lease = TypeOf(value.address);
        auto safe = RenumberPrefabValueReferences(allocator_, types_, copy, lease,
                                                  set_.typeVersions.View(), map_.View());
        if (!safe) {
            return Result<void>::Failure(safe.Error());
        }

        if (!safe.Value()) {
            return NeedsReview(value.address, failure);
        }

        if (auto noted = NoteType(lease); !noted) {
            return noted;
        }

        if (auto pushed = out_.values.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    for (usize index = 0; index < set_.keys.Size(); ++index) {
        if (keepKeys_[index] == 0) {
            continue;
        }

        // key 값은 참조가 될 수 없다(IsPrefabKeyedMapValueKind) — 번호를 다시 쓰지 않는다.
        const PrefabKeyOverride& key = set_.keys[index];
        PrefabKeyOverride copy(setAllocator);
        copy.address = map_[key.address - 1];
        copy.keyKind = key.keyKind;
        copy.removed = key.removed;
        copy.valueWireType = key.valueWireType;
        if (!copy.path.TryAppend(key.path.View()) || !copy.key.TryAppend(key.key.View()) ||
            !copy.value.TryAppend(key.value.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto noted = NoteType(TypeOf(key.address)); !noted) {
            return noted;
        }

        if (auto pushed = out_.keys.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        if (keepAdded_[index] == 0) {
            continue;
        }

        const PrefabAddedNode& node = set_.added[index];
        const uint32 address = static_cast<uint32>(set_.archetypeNodes + index + 1);
        PrefabAddedNode copy(setAllocator);
        copy.kind = node.kind;
        copy.parent = map_[node.parent - 1];
        copy.subobject = node.subobject;
        copy.type = node.type;
        copy.name = node.name;
        copy.schemaVersion = node.schemaVersion;
        copy.transform = node.transform;
        if (!copy.record.TryAppend(node.record.View()) || !copy.prefab.TryAssign(node.prefab)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto safe = RenumberPrefabRecordReferences(allocator_, types_, copy.record,
                                                   node.record.View(), map_.View());
        if (!safe) {
            return Result<void>::Failure(safe.Error());
        }

        if (!safe.Value()) {
            return NeedsReview(address, failure);
        }

        if (auto pushed = out_.added.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    for (usize index = 0; index < set_.removed.Size(); ++index) {
        if (keepRemoved_[index] != 0) {
            if (auto pushed = out_.removed.TryPushBack(map_[set_.removed[index] - 1]); !pushed) {
                return pushed;
            }
        }
    }

    // 수집은 typeVersions에 값·key를 둔 노드의 타입 행만 쓴다 — 남긴 항목 노드 타입 행만 둔다.
    for (const PrefabTypeVersion& row : set_.typeVersions) {
        for (const Guid& type : usedTypes_) {
            if (type == row.type) {
                if (auto pushed = out_.typeVersions.TryPushBack(row); !pushed) {
                    return pushed;
                }

                break;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> UnpackLayerExtractor::Run(uint32& dropped, AssetDiagnostic* failure) noexcept {
    auto fail = [&](ErrorCode error) noexcept {
        ClearPrefabOverrideSet(out_);
        return UnpackLayerFail<void>(failure, error, input_.asset);
    };
    if (auto ok = Classify(); !ok) {
        return fail(ok.Error());
    }

    if (auto ok = ReadTypes(); !ok) {
        return fail(ok.Error());
    }

    if (auto ok = Decide(dropped, failure); !ok) {
        return fail(ok.Error());
    }

    if (auto ok = MarkAddresses(); !ok) {
        return fail(ok.Error());
    }

    if (auto ok = EmitAddresses(); !ok) {
        return fail(ok.Error());
    }

    if (auto ok = EmitEntries(failure); !ok) {
        return fail(ok.Error());
    }

    // SoftEntityId 값은 A 지역 Entity다 — J 지역·Level 지역으로 바꾸고 J spawn이 만들지 않는
    // 대상은 지운다(16.33.8절 B3).
    if (auto ok = RemapPrefabOverrideSetEntities(allocator_, out_, input_.entities, true); !ok) {
        return fail(ok.Error());
    }

    return Result<void>::Success();
}

// 층 사슬 원소 하나(저장물 해석 입력)다.
struct UnpackChainLink {
    AssetId asset{};
    UniquePtr<PrefabArchetypeInput> input;
};

// J 하나를 만드는 곳이다.
class UnpackLayerBuilder {
public:
    UnpackLayerBuilder(PrefabLevelPlacements& placements, EditorPackageSet& set,
                       PrefabInstanceId instance, const PrefabInstanceRecord& record,
                       Span<const ObjectHandle> live, PrefabUnpackLayers& out,
                       AssetDiagnostic* failure) noexcept
        : placements_(placements), set_(set), instance_(instance), record_(record), live_(live),
          out_(out), failure_(failure), allocator_(placements.GetAllocator()),
          world_(placements.Prefabs().GetWorld()), types_(world_.Objects().Types()),
          archetype_(*record.archetype), asset_(record.asset), nodeTypes_(allocator_),
          nodeLayers_(allocator_), chain_(allocator_), liveSet_(allocator_),
          failedGuids_(allocator_), instanceFrame_(allocator_) {
    }

    Result<void> Run() noexcept;

private:
    // 한 층 L 만들기 상태다.
    struct Layer {
        explicit Layer(Allocator& allocator) noexcept
            : frame(allocator), layerFrame(allocator), acc(allocator), seed(allocator),
              table(allocator) {
        }

        Guid node;
        AssetId prefab{};
        Transform transform;
        Guid instanceGuid;
        // J 틀과 A의 [L] 행 Entity 경로(F_L)다.
        Array<Guid> frame;
        Array<Guid> layerFrame;
        // 쌓는 집합과 시작 집합 O다.
        PrefabOverrideSet acc;
        PrefabOverrideSet seed;
        // 쌓을 사슬 원소 번호(chain_ 번호 — 큰 쪽부터)다. 끝값 다음이 I 집합이다.
        usize firstStep = 0;
        bool startsInInstance = false;
        Array<EntityRemap> table;
    };

    Result<void> Fail(ErrorCode error,
                      AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
        return UnpackLayerFail<void>(failure_, error, asset_, code);
    }

    Result<void> ReadNodeLayers() noexcept;
    Result<void> ReadChain() noexcept;
    Result<void> FindOrigin(Layer& layer) noexcept;
    Result<void> Prepare(Layer& layer, const PrefabArchetypePath& row) noexcept;
    Result<SharedPtr<const PrefabArchetype>> ResolveLayer(const Layer& layer,
                                                          const PrefabOverrideSet& overrides,
                                                          AssetLease* lease) noexcept;
    Result<void> BuildTable(Layer& layer, const PrefabArchetype& first) noexcept;
    // step은 sigma를 가진 사슬 prefab이다(빈 값이면 레벨 인스턴스 I 집합).
    Result<void> Stack(Layer& layer, AssetId step, const PrefabOverrideSet& sigma,
                       Span<const PrefabOverrideEntryRef> skip) noexcept;
    Result<void> BuildPart(Layer& layer) noexcept;
    // 층 집합 set에 옛 스키마 버전 타입 행·추가 노드가 있으면 set으로 푼 층 원형으로 올린다
    // (Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.2절 M8 — 쌓기의 Merge는 같은 타입의
    // 버전이 다르면 거부하고 추적 기록 집합은 이미 지금 버전이다).
    Result<void> UpgradeLayerSet(const Layer& layer, PrefabOverrideSet& set) noexcept;
    // set에 등록된 지금 버전보다 낮은 타입 행·추가 노드 Record가 있는가(풀기 전 값싼 판정).
    bool HasOlderVersions(const PrefabOverrideSet& set) const noexcept;
    Result<void> BuildLayer(const PrefabArchetypePath& row) noexcept;
    // 층 layer에 귀속한 A 노드 가운데 살아 있는 I Actor가 있는가(없으면 빈 층 — B6).
    bool HasLiveActor(const Guid& layer) const noexcept;
    Guid InstanceAddedLayer(usize index) const noexcept;

    PrefabLevelPlacements& placements_;
    EditorPackageSet& set_;
    PrefabInstanceId instance_;
    const PrefabInstanceRecord& record_;
    Span<const ObjectHandle> live_;
    PrefabUnpackLayers& out_;
    AssetDiagnostic* failure_;
    Allocator& allocator_;
    World& world_;
    TypeRegistry& types_;
    const PrefabArchetype& archetype_;
    AssetId asset_;
    PrefabNodeTypeTable nodeTypes_;
    // A 노드마다 층 머리다(소유 root 노드 경로 머리 — 본문은 빈 Guid).
    Array<Guid> nodeLayers_;
    // [P, P의 기준, …, 기준 없는 B]다.
    Array<UnpackChainLink> chain_;
    HashSet<ObjectHandle> liveSet_;
    // 같은 Level 보관 배치의 instanceGuid다.
    Array<Guid> failedGuids_;
    // Frame(I)(비면 [I])다.
    Array<Guid> instanceFrame_;
    Guid levelOwner_;
};

Result<void> UnpackLayerBuilder::ReadNodeLayers() noexcept {
    if (auto read = nodeTypes_.Read(types_, archetype_); !read) {
        Log::Error(LogPrefabUnpackLayers,
                   "Prefab {Prefab} unpack: archetype node types are not usable", asset_.value);
        return Fail(read.Error());
    }

    const Span<const GraphNodeTableEntry> table = nodeTypes_.Table();
    const uint32 count = archetype_.NodeCount();
    if (table.Size() != count || !nodeLayers_.TryResize(count)) {
        return Fail(table.Size() != count ? ErrorCode::CorruptData : ErrorCode::OutOfMemory);
    }

    const Span<const PrefabArchetypePath> paths = archetype_.Paths();
    const Span<const uint32> nodePaths = archetype_.NodePaths();
    // Outer는 자기보다 앞 번호다 — 앞에서부터 root의 머리를 잇는다.
    for (uint32 node = 0; node < count; ++node) {
        const uint32 outer = table[node].outer;
        if (outer != 0 && outer <= node) {
            nodeLayers_[node] = nodeLayers_[outer - 1];
            continue;
        }

        const Span<const Guid> path = paths[nodePaths[node]].path.View();
        nodeLayers_[node] = path.IsEmpty() ? Guid{} : path[0];
    }

    return Result<void>::Success();
}

Result<void> UnpackLayerBuilder::ReadChain() noexcept {
    AssetId asset = asset_;
    while (!asset.IsNull()) {
        if (chain_.Size() > MaxPrefabBaseDepth) {
            Log::Error(LogPrefabUnpackLayers,
                       "Prefab {Prefab} unpack: the variant chain is deeper than the limit",
                       asset_.value);
            return Fail(ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabDepthExceeded);
        }

        auto made = UniquePtr<PrefabArchetypeInput>::TryMake(allocator_, allocator_);
        if (!made) {
            return Fail(ErrorCode::OutOfMemory);
        }

        UnpackChainLink link;
        link.asset = asset;
        link.input = Move(made.Value());
        if (auto copied = CopyPrefabPackageInput(set_, asset, *link.input, failure_); !copied) {
            return Fail(copied.Error());
        }

        const AssetId base = link.input->base;
        if (auto pushed = chain_.TryPushBack(Move(link)); !pushed) {
            return Fail(pushed.Error());
        }

        asset = base;
    }

    return Result<void>::Success();
}

Result<void> UnpackLayerBuilder::FindOrigin(Layer& layer) noexcept {
    auto mismatch = [&](AssetId stored) noexcept {
        Log::Error(LogPrefabUnpackLayers,
                   "Prefab {Prefab} instance {Instance} cannot be unpacked one level: nested "
                   "layer {Layer} is prefab {Stored} in the saved prefabs but {Current} in the "
                   "instance archetype; rebase first",
                   asset_.value, record_.instanceGuid, layer.node, stored.value,
                   layer.prefab.value);
        return Fail(ErrorCode::InvalidArgument);
    };
    // 가장 깊은 B의 중첩 배치다.
    const PrefabArchetypeInput& deepest = *chain_[chain_.Size() - 1].input;
    for (const PrefabPlacement& nested : deepest.nested) {
        if (nested.instanceGuid != layer.node) {
            continue;
        }

        if (nested.prefab.asset != layer.prefab) {
            return mismatch(nested.prefab.asset);
        }

        if (auto copied = CopyPrefabOverrideSet(nested.overrides, layer.seed); !copied) {
            return Fail(copied.Error());
        }

        layer.firstStep = chain_.Size() - 1;
        layer.startsInInstance = false;
        return Result<void>::Success();
    }

    // variant 사슬(기준 쪽부터)과 I 집합의 추가 중첩이다 — O는 빈 집합이고 쌓기는 그 집합부터다.
    auto findAdded = [&](const PrefabOverrideSet& sigma) noexcept -> const PrefabAddedNode* {
        for (usize index = 0; index < sigma.added.Size(); ++index) {
            const PrefabAddedNode& node = sigma.added[index];
            if (node.kind == PrefabAddedNodeKind::NestedInstance &&
                sigma.addresses[sigma.archetypeNodes + index].node == layer.node) {
                return &node;
            }
        }

        return nullptr;
    };
    for (usize link = chain_.Size(); link > 0; --link) {
        const PrefabAddedNode* node = findAdded(chain_[link - 1].input->overrides);
        if (node == nullptr) {
            continue;
        }

        if (node->prefab.asset != layer.prefab) {
            return mismatch(node->prefab.asset);
        }

        // firstStep은 그 집합 자신을 포함한다(시작 집합 O가 비었으므로 쌓는 차례에 넣는다).
        layer.firstStep = link;
        layer.startsInInstance = false;
        return Result<void>::Success();
    }

    if (const PrefabAddedNode* node = findAdded(record_.overrides)) {
        if (node->prefab.asset != layer.prefab) {
            return mismatch(node->prefab.asset);
        }

        layer.firstStep = 0;
        layer.startsInInstance = true;
        return Result<void>::Success();
    }

    Log::Error(LogPrefabUnpackLayers,
               "Prefab {Prefab} instance {Instance} cannot be unpacked one level: nested layer "
               "{Layer} is not in the saved prefabs or the instance overrides; rebase first",
               asset_.value, record_.instanceGuid, layer.node);
    return Fail(ErrorCode::InvalidArgument);
}

Result<SharedPtr<const PrefabArchetype>>
UnpackLayerBuilder::ResolveLayer(const Layer& layer, const PrefabOverrideSet& overrides,
                                 AssetLease* lease) noexcept {
    PrefabPlacement placement(allocator_);
    placement.instanceGuid = layer.instanceGuid;
    placement.prefab.asset = layer.prefab;
    placement.transform = layer.transform;
    if (auto copied = CopyPrefabOverrideSet(overrides, placement.overrides); !copied) {
        return UnpackLayerFail<SharedPtr<const PrefabArchetype>>(failure_, copied.Error(), asset_);
    }

    if (!placement.entityFrame.TryAppend(layer.frame.View())) {
        return UnpackLayerFail<SharedPtr<const PrefabArchetype>>(failure_, ErrorCode::OutOfMemory,
                                                                 asset_);
    }

    auto resolved = ResolvePrefabPlacement(placements_, placement, failure_);
    if (!resolved) {
        return UnpackLayerFail<SharedPtr<const PrefabArchetype>>(failure_, resolved.Error(),
                                                                 layer.prefab);
    }

    SharedPtr<const PrefabArchetype> spawned = resolved.Value().Spawned();
    if (lease != nullptr && resolved.Value().layered.Get() == nullptr) {
        *lease = Move(resolved.Value().source.lease);
    }

    return Result<SharedPtr<const PrefabArchetype>>::Success(Move(spawned));
}

Guid UnpackLayerBuilder::InstanceAddedLayer(usize index) const noexcept {
    const PrefabOverrideSet& set = record_.overrides;
    for (usize depth = 0; depth <= set.added.Size(); ++depth) {
        const PrefabAddedNode& node = set.added[index];
        if (node.kind == PrefabAddedNodeKind::NestedInstance) {
            return set.addresses[set.archetypeNodes + index].node;
        }

        if (node.parent == 0) {
            return Guid{};
        }

        if (node.parent <= set.archetypeNodes) {
            const PrefabNodeAddress& address = set.addresses[node.parent - 1];
            auto found = archetype_.FindNode(address);
            if (found) {
                return nodeLayers_[found.Value()];
            }

            return address.instancePath.IsEmpty() ? Guid{} : address.instancePath[0];
        }

        index = node.parent - set.archetypeNodes - 1;
    }

    return Guid{};
}

Result<void> UnpackLayerBuilder::BuildTable(Layer& layer, const PrefabArchetype& first) noexcept {
    Array<EntityRemap>& table = layer.table;
    table.Clear();
    const Span<const Guid> layerFrame = layer.layerFrame.View();
    // J 원형 노드(지운 노드 포함): A 지역 = DerivePrefabAddressEntity(F_L, J 지역)이다.
    for (uint32 node = 0; node < first.NodeCount(); ++node) {
        const Guid local = first.NodeEntity(node);
        if (auto pushed =
                table.TryPushBack(EntityRemap{DerivePrefabAddressEntity(layerFrame, local), local});
            !pushed) {
            return Fail(pushed.Error());
        }
    }

    // O 추가 노드: A의 ([L], G') Entity → G'.
    const PrefabOverrideSet& seed = layer.seed;
    for (usize index = seed.archetypeNodes; index < seed.addresses.Size(); ++index) {
        const Guid added = seed.addresses[index].node;
        if (auto pushed =
                table.TryPushBack(EntityRemap{DerivePrefabAddressEntity(layerFrame, added), added});
            !pushed) {
            return Fail(pushed.Error());
        }
    }

    // J 밖 A 노드와 I 추가 노드: Level 지역 Entity(만들지 않았으면 지운다).
    const Span<const Guid> frame = record_.entityFrame.View();
    for (uint32 node = 0; node < archetype_.NodeCount(); ++node) {
        if (nodeLayers_[node] == layer.node) {
            continue;
        }

        const Guid local = archetype_.NodeEntity(node);
        const bool made = node < record_.nodes.Size() && !record_.nodes[node].IsNull();
        const Guid level = made ? PrefabInstanceEntity(record_.instanceGuid, frame, local) : Guid{};
        if (auto pushed = table.TryPushBack(EntityRemap{local, level}); !pushed) {
            return Fail(pushed.Error());
        }
    }

    const PrefabOverrideSet& own = record_.overrides;
    for (usize index = 0; index < own.added.Size(); ++index) {
        if (own.added[index].kind == PrefabAddedNodeKind::NestedInstance ||
            InstanceAddedLayer(index) == layer.node) {
            continue;
        }

        const Guid added = own.addresses[own.archetypeNodes + index].node;
        const bool made = index < record_.added.Size() && !record_.added[index].handle.IsNull();
        const Guid level = made ? PrefabInstanceEntity(record_.instanceGuid, frame, added) : Guid{};
        if (auto pushed = table.TryPushBack(EntityRemap{added, level}); !pushed) {
            return Fail(pushed.Error());
        }
    }

    table.Sort([](const EntityRemap& left, const EntityRemap& right) noexcept {
        return GuidLess(left.from, right.from);
    });
    return Result<void>::Success();
}

Result<void> UnpackLayerBuilder::Stack(Layer& layer, AssetId step, const PrefabOverrideSet& sigma,
                                       Span<const PrefabOverrideEntryRef> skip) noexcept {
    auto stack = ResolveLayer(layer, layer.acc, nullptr);
    if (!stack) {
        return Result<void>::Failure(stack.Error());
    }

    PrefabOverrideSet canonical(allocator_);
    if (auto made = CanonicalizePrefabOverrideSet(archetype_, sigma, canonical, failure_); !made) {
        return Fail(made.Error());
    }

    UnpackExtractInput input;
    input.instance = &archetype_;
    input.instanceTypes = &nodeTypes_;
    input.nodeLayers = nodeLayers_.View();
    input.set = &canonical;
    input.skip = skip;
    input.layer = layer.node;
    input.stack = stack.Value().Get();
    input.acc = &layer.acc;
    input.entities = layer.table.View();
    input.asset = asset_;
    PrefabOverrideSet part(allocator_);
    UnpackLayerExtractor extractor(allocator_, types_, input, part);
    if (auto extracted = extractor.Run(out_.droppedEntries, failure_); !extracted) {
        return extracted;
    }

    if (auto upgraded = UpgradeLayerSet(layer, part); !upgraded) {
        return upgraded;
    }

    PrefabOverrideSet merged(allocator_);
    Array<PrefabOverrideIssue> issues(allocator_);
    if (auto made = MergePrefabOverrideSets(allocator_, types_, *stack.Value(), layer.acc, part,
                                            merged, &issues);
        !made) {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        if (!issues.IsEmpty()) {
            code = issues[0].code;
        }

        if (code == AssetDiagnosticCode::PrefabOverrideNeedsReview && step != AssetId{}) {
            Log::Error(LogPrefabUnpackLayers,
                       "Prefab {Prefab} unpack: the overrides of nested layer {Layer} in chain "
                       "prefab {Step} cannot be stacked (type versions differ); re-save the "
                       "chain prefabs first",
                       asset_.value, layer.node, step.value);
        } else if (code == AssetDiagnosticCode::PrefabOverrideNeedsReview) {
            Log::Error(LogPrefabUnpackLayers,
                       "Prefab {Prefab} instance {Instance} unpack: its overrides of nested layer "
                       "{Layer} cannot be stacked on the chain (type versions differ); re-save "
                       "the chain prefabs or save the level first",
                       asset_.value, record_.instanceGuid, layer.node);
        }

        return Fail(made.Error(), code);
    }

    if (auto copied = CopyPrefabOverrideSet(merged, layer.acc); !copied) {
        return Fail(copied.Error());
    }

    return Result<void>::Success();
}

Result<void> UnpackLayerBuilder::Prepare(Layer& layer, const PrefabArchetypePath& row) noexcept {
    layer.node = row.path[0];
    layer.prefab = row.prefab;
    if (row.transforms.Size() != 1) {
        return Fail(ErrorCode::CorruptData);
    }

    const Span<const Guid> entityPath =
        row.entityPath.IsEmpty() ? row.path.View() : row.entityPath.View();
    if (!layer.layerFrame.TryAppend(entityPath) || !layer.frame.TryAppend(instanceFrame_.View()) ||
        !layer.frame.TryAppend(entityPath)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    // 틀 자체가 한도를 넘으면 해석 전에 거부한다(J 원형 경로까지 더한 한도는 BuildPart가 본다).
    if (layer.frame.Size() > MaxPrefabEntityPathDepth) {
        Log::Error(LogPrefabUnpackLayers,
                   "Prefab {Prefab} instance {Instance} cannot be unpacked one level: nested "
                   "layer {Layer} would need an entity frame longer than the limit",
                   asset_.value, record_.instanceGuid, layer.node);
        return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabDepthExceeded);
    }

    layer.instanceGuid = DeriveGuid(PrefabUnpackedNestedDomain, record_.instanceGuid, layer.node);
    // UE Child × Parent 순(T_J = T_L 다음 T_I) — shear면 거부한다.
    auto combined = Transform::TryMultiply(row.transforms[0], record_.transform);
    if (!combined) {
        if (combined.Error() == ErrorCode::Unsupported) {
            Log::Error(LogPrefabUnpackLayers,
                       "Prefab {Prefab} instance {Instance} cannot be unpacked one level: nested "
                       "layer {Layer} placement combined with the instance transform is sheared",
                       asset_.value, record_.instanceGuid, layer.node);
            return Fail(ErrorCode::Unsupported, AssetDiagnosticCode::PrefabTransformShear);
        }

        return Fail(combined.Error());
    }

    layer.transform = combined.Value();
    // 열쇠 겹침(추적 표·같은 Level 보관 배치)이다.
    const Guid key = PrefabInstanceKey(levelOwner_, layer.instanceGuid);
    bool taken = placements_.Prefabs().FindInstanceByGuid(key).IsValid();
    for (const Guid& failed : failedGuids_) {
        taken = taken || failed == layer.instanceGuid;
    }

    if (taken) {
        Log::Error(LogPrefabUnpackLayers,
                   "Prefab {Prefab} instance {Instance} cannot be unpacked one level: the "
                   "remaining instance {Remaining} of nested layer {Layer} already exists in the "
                   "level",
                   asset_.value, record_.instanceGuid, layer.instanceGuid, layer.node);
        return Fail(ErrorCode::InvalidArgument);
    }

    return FindOrigin(layer);
}

bool UnpackLayerBuilder::HasLiveActor(const Guid& layer) const noexcept {
    for (uint32 node = 0; node < archetype_.NodeCount() && node < record_.nodes.Size(); ++node) {
        if (nodeLayers_[node] == layer && liveSet_.Contains(record_.nodes[node])) {
            return true;
        }
    }

    return false;
}

Result<void> UnpackLayerBuilder::BuildLayer(const PrefabArchetypePath& row) noexcept {
    // --- 빈 층(B6): 살아 있는 Actor가 없으면 쌓기 전에 버린다(쌓기·뽑기 거부로 풀기 전체가 막히지
    // 않게) ---
    if (!HasLiveActor(row.path[0])) {
        Log::Warning(LogPrefabUnpackLayers,
                     "Prefab {Prefab} instance {Instance}: nested layer {Layer} has no live "
                     "actor; it is unpacked without a remaining instance and its override "
                     "entries are dropped",
                     asset_.value, record_.instanceGuid, row.path[0]);
        ++out_.droppedLayers;
        return Result<void>::Success();
    }

    Layer layer(allocator_);
    if (auto prepared = Prepare(layer, row); !prepared) {
        return prepared;
    }

    if (auto copied = CopyPrefabOverrideSet(layer.seed, layer.acc); !copied) {
        return Fail(copied.Error());
    }

    if (auto upgraded = UpgradeLayerSet(layer, layer.acc); !upgraded) {
        return upgraded;
    }

    // 값 대응표는 시작 층 원형으로 만든다(쌓는 집합은 추가 중첩을 더하지 않는다 — 노드 집합이
    // 같다).
    auto first = ResolveLayer(layer, layer.acc, nullptr);
    if (!first) {
        return Result<void>::Failure(first.Error());
    }

    if (auto built = BuildTable(layer, *first.Value()); !built) {
        return built;
    }

    // --- 쌓기: 기준 쪽 variant 층부터 P까지, 마지막이 I 집합이다 ---
    if (!layer.startsInInstance) {
        for (usize link = layer.firstStep; link > 0; --link) {
            const UnpackChainLink& step = chain_[link - 1];
            if (auto stacked = Stack(layer, step.asset, step.input->overrides, {}); !stacked) {
                return stacked;
            }
        }
    }

    if (auto stacked = Stack(layer, AssetId{}, record_.overrides, record_.unapplied.View());
        !stacked) {
        return stacked;
    }

    return BuildPart(layer);
}

bool UnpackLayerBuilder::HasOlderVersions(const PrefabOverrideSet& set) const noexcept {
    auto older = [&](const Guid& type, uint32 version) noexcept {
        auto lease = types_.Acquire(type);
        return lease && lease.Value().Schema().version > version;
    };
    for (const PrefabTypeVersion& row : set.typeVersions) {
        if (older(row.type, row.version)) {
            return true;
        }
    }

    for (const PrefabAddedNode& node : set.added) {
        if (node.kind == PrefabAddedNodeKind::Object && !node.record.IsEmpty() &&
            older(node.type, node.schemaVersion)) {
            return true;
        }
    }

    return false;
}

Result<void> UnpackLayerBuilder::UpgradeLayerSet(const Layer& layer,
                                                 PrefabOverrideSet& set) noexcept {
    if (!HasOlderVersions(set)) {
        return Result<void>::Success();
    }

    // 집합의 추가 중첩(층 원형)까지 담은 원형이어야 주소가 맞는다 — 그 집합으로 푼다.
    auto resolved = ResolveLayer(layer, set, nullptr);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    PrefabOverrideSet upgraded(allocator_);
    auto migrated =
        MigratePrefabOverrideSet(allocator_, *resolved.Value(), types_, set, false, upgraded);
    if (!migrated) {
        return Fail(migrated.Error());
    }

    if (migrated.Value()) {
        set = Move(upgraded);
    }

    return Result<void>::Success();
}

Result<void> UnpackLayerBuilder::BuildPart(Layer& layer) noexcept {
    AssetLease lease;
    auto resolved = ResolveLayer(layer, layer.acc, &lease);
    if (!resolved) {
        return Result<void>::Failure(resolved.Error());
    }

    const SharedPtr<const PrefabArchetype>& shared = resolved.Value();
    const PrefabArchetype& remaining = *shared;
    auto contract = [&](const char* reason) noexcept {
        Log::Error(LogPrefabUnpackLayers,
                   "Prefab {Prefab} instance {Instance} cannot be unpacked one level: nested "
                   "layer {Layer} does not match the instance objects ({Reason})",
                   asset_.value, record_.instanceGuid, layer.node, StringView(reason));
        return Fail(ErrorCode::InvalidArgument);
    };
    // --- Entity 경로 한도 ---
    uint32 longest = 0;
    for (const PrefabArchetypePath& path : remaining.Paths()) {
        const usize length = path.entityPath.IsEmpty() ? path.path.Size() : path.entityPath.Size();
        longest = length > longest ? static_cast<uint32>(length) : longest;
    }

    if (layer.frame.Size() + longest > MaxPrefabEntityPathDepth) {
        Log::Error(LogPrefabUnpackLayers,
                   "Prefab {Prefab} instance {Instance} cannot be unpacked one level: nested "
                   "layer {Layer} would need an entity path longer than the limit",
                   asset_.value, record_.instanceGuid, layer.node);
        return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabDepthExceeded);
    }

    PrefabNodeTypeTable types(allocator_);
    if (auto read = types.Read(types_, remaining); !read) {
        return Fail(read.Error());
    }

    const PrefabOverrideSet& merged = layer.acc;
    const uint32 count = remaining.NodeCount();
    const Span<const GraphNodeTableEntry> table = types.Table();
    // --- 지운 노드와 그 Outer 자손(merged removed) ---
    Array<uint8> removed(allocator_);
    if (!removed.TryResize(count)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (uint8& mark : removed) {
        mark = 0;
    }

    for (const uint32 address : merged.removed) {
        auto found = remaining.FindNode(merged.addresses[address - 1]);
        if (found) {
            removed[found.Value()] = 1;
        }
    }

    for (uint32 node = 0; node < count; ++node) {
        const uint32 outer = table[node].outer;
        if (outer != 0 && outer <= node && removed[outer - 1] != 0) {
            removed[node] = 1;
        }
    }

    // --- J 원형 노드 ↔ A ([L] ++ path, X) ---
    auto made = UniquePtr<PrefabInstanceRecord>::TryMake(allocator_, allocator_);
    if (!made) {
        return Fail(ErrorCode::OutOfMemory);
    }

    PrefabInstanceRecord& record = *made.Value();
    Array<uint8> claimed(allocator_);
    Array<uint8> adopted(allocator_);
    Array<Guid> path(allocator_);
    if (!claimed.TryResize(archetype_.NodeCount()) || !adopted.TryResize(archetype_.NodeCount()) ||
        !record.nodes.TryResize(count)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < claimed.Size(); ++index) {
        claimed[index] = 0;
        adopted[index] = 0;
    }

    auto findInInstance = [&](Span<const Guid> rest, const Guid& node,
                              bool underLayer) noexcept -> Result<uint32> {
        path.Clear();
        if ((underLayer && !path.TryPushBack(layer.node)) || !path.TryAppend(rest)) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }

        auto found = archetype_.FindNode(path.View(), node);
        if (!found) {
            return found.Error() == ErrorCode::NotFound ? Result<uint32>::Success(UnpackLayerNoNode)
                                                        : Result<uint32>::Failure(found.Error());
        }

        return Result<uint32>::Success(found.Value());
    };
    const Span<const PrefabArchetypePath> paths = remaining.Paths();
    const Span<const uint32> nodePaths = remaining.NodePaths();
    for (uint32 node = 0; node < count; ++node) {
        const PrefabNodeInfo& info = remaining.NodeInfo()[node];
        auto found = findInInstance(paths[nodePaths[node]].path.View(), info.node, true);
        if (!found) {
            return Fail(found.Error());
        }

        if (found.Value() == UnpackLayerNoNode) {
            if (removed[node] == 0) {
                return contract("a node of the remaining instance is missing from the instance");
            }

            record.nodes[node] = ObjectHandle{};
            continue;
        }

        const uint32 at = found.Value();
        const PrefabNodeInfo& mine = archetype_.NodeInfo()[at];
        if (mine.kind != info.kind || mine.subobject != info.subobject || claimed[at] != 0 ||
            nodeLayers_[at] != layer.node) {
            return contract("a node kind, subobject or owner differs");
        }

        claimed[at] = 1;
        record.nodes[node] = at < record_.nodes.Size() ? record_.nodes[at] : ObjectHandle{};
        // 스크립트 재생성이 잃은 노드는 J 번호로 옮긴다(Docs/Design/ScriptRuntime/
        // 28-EI6-Plan.ko.md 32.81절 c6c2-D1 — node 오름차순이라 정렬이 지켜진다).
        if (UnpackLayerSortedHas(record_.lostNodes.View(), at) &&
            !record.lostNodes.TryPushBack(node)) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    // --- 추가 노드(merged added 순): I 추가 → O 추가 A ([L], G) → variant 추가 A ([], G) ---
    const PrefabOverrideSet& own = record_.overrides;
    // J 추가 노드마다 스크립트 재생성이 잃었는지(1)다(c6c2-D2).
    Array<uint8> addedLost(allocator_);
    if (!record.added.TryReserve(merged.added.Size()) ||
        !addedLost.TryResize(merged.added.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < addedLost.Size(); ++index) {
        addedLost[index] = 0;
    }

    for (usize index = 0; index < merged.added.Size(); ++index) {
        PrefabSpawnedNode spawned;
        spawned.node = merged.addresses[merged.archetypeNodes + index].node;
        if (merged.added[index].kind != PrefabAddedNodeKind::NestedInstance) {
            bool matched = false;
            for (usize mine = 0; mine < own.added.Size() && !matched; ++mine) {
                if (own.addresses[own.archetypeNodes + mine].node == spawned.node) {
                    spawned.handle =
                        mine < record_.added.Size() ? record_.added[mine].handle : ObjectHandle{};
                    // 재생성이 잃은 추가 노드는 옛 항목 unapplied에 (Added, mine)으로 남았다.
                    const bool lostAdded =
                        spawned.handle.IsNull() &&
                        UnpackLayerHasEntry(record_.unapplied.View(),
                                            PrefabOverrideEntryKind::Added, mine);
                    addedLost[index] = lostAdded ? 1 : 0;
                    matched = true;
                }
            }

            for (int pass = 0; pass < 2 && !matched; ++pass) {
                auto found = findInInstance({}, spawned.node, pass == 0);
                if (!found) {
                    return Fail(found.Error());
                }

                const uint32 at = found.Value();
                if (at == UnpackLayerNoNode) {
                    continue;
                }

                if (claimed[at] != 0 || nodeLayers_[at] != layer.node) {
                    return contract("an added node is claimed twice or owned by another layer");
                }

                claimed[at] = 1;
                adopted[at] = 1;
                spawned.handle = at < record_.nodes.Size() ? record_.nodes[at] : ObjectHandle{};
                addedLost[index] = UnpackLayerSortedHas(record_.lostNodes.View(), at) ? 1 : 0;
                matched = true;
            }

            if (!matched) {
                return contract("an added node of the remaining instance has no object");
            }
        }

        (void)record.added.TryPushBack(spawned);
    }

    // --- A의 L 귀속 노드는 모두 짝이 있다(짝 없는 선언 subobject는 Outer가 추가 노드일 때만) ---
    const Span<const GraphNodeTableEntry> instanceTable = nodeTypes_.Table();
    for (uint32 node = 0; node < archetype_.NodeCount(); ++node) {
        if (nodeLayers_[node] != layer.node || claimed[node] != 0) {
            continue;
        }

        // 만들지 않은 노드(I나 사슬이 지운 O·variant 추가 노드와 그 선언 subobject)는 J에 짝이
        // 없다 — merged가 그 추가 노드를 지웠다.
        if (node >= record_.nodes.Size() || record_.nodes[node].IsNull()) {
            claimed[node] = 1;
            continue;
        }

        // 여기 오는 선언 subobject는 merged에 DeclaredSubobject 추가 항목이 없다(있으면 추가 항목
        // 루프가 짝짓고 잃은 표시를 세운다). 그래서 재생성이 이 노드를 잃었어도 그 주소의 값·키가
        // 없고 J 원형 노드도 아니라 J로 옮길 잃은 표시가 없다(32장 32.82절 nit 1).
        const uint32 outer = instanceTable[node].outer;
        const bool subobject = archetype_.NodeInfo()[node].kind == PrefabNodeKind::ClassSubobject;
        if (!subobject || outer == 0 || outer > node || adopted[outer - 1] == 0) {
            return contract("a node of the instance has no counterpart in the remaining instance");
        }

        claimed[node] = 1;
        adopted[node] = 1;
    }

    // --- 실효 루트(지운 루트를 뺀 Roots() 순, 그다음 추가 루트 주소 순)의 살아 있는 Actor와
    // Entity 대조 ---
    auto addRoot = [&](ObjectHandle actor, const Guid& local,
                       const ComponentAnchorFrame& frame) noexcept -> Result<void> {
        if (actor.IsNull() || !liveSet_.Contains(actor)) {
            return Result<void>::Success();
        }

        auto entity =
            world_.With<Actor>(actor, [](Actor& value) noexcept { return value.GetEntityGuid(); });
        const Guid expected = PrefabInstanceEntity(layer.instanceGuid, layer.frame.View(), local);
        if (!entity || entity.Value() != expected) {
            return contract("an actor entity differs from the remaining instance entity");
        }

        if (auto pushed = record.actors.TryPushBack(actor); !pushed) {
            return Fail(pushed.Error());
        }

        // 앵커 있는 root Component만 다시 건다(부착을 바꿔 앵커가 지워진 root는 그대로 둔다).
        auto component =
            world_.With<Actor>(actor, [](Actor& value) noexcept { return value.RootComponent(); });
        if (!component || component.Value().IsNull() ||
            !world_.GetComponentAnchor(component.Value())) {
            return Result<void>::Success();
        }

        PrefabUnpackLayerRoot entry;
        entry.component = component.Value();
        entry.anchor = layer.transform;
        entry.frame = frame;
        if (auto pushed = out_.roots.TryPushBack(entry); !pushed) {
            return Fail(pushed.Error());
        }

        return Result<void>::Success();
    };
    for (const uint32 root : remaining.Roots()) {
        if (removed[root] != 0) {
            continue;
        }

        auto frame = MakePrefabPathAnchorFrame(remaining, nodePaths[root]);
        if (!frame) {
            return Fail(frame.Error());
        }

        if (auto added = addRoot(record.nodes[root], remaining.NodeEntity(root), frame.Value());
            !added) {
            return added;
        }
    }

    // 추가 루트(O 추가 Actor — 추가 노드는 항등 frame, Entity는 NodeGuid)다.
    for (usize index = 0; index < merged.added.Size(); ++index) {
        const PrefabAddedNode& node = merged.added[index];
        if (node.kind != PrefabAddedNodeKind::Object || node.parent != 0) {
            continue;
        }

        if (auto added = addRoot(record.added[index].handle, record.added[index].node,
                                 ComponentAnchorFrame{});
            !added) {
            return added;
        }
    }

    // 층에 살아 있는 Actor가 있었으므로(BuildLayer) J Actor가 비면 대응이 어긋난 것이다.
    if (record.actors.IsEmpty()) {
        return contract("no live actor of the layer is a root of the remaining instance");
    }

    // 넘겨받는 객체는 살아 있는 것만이다(지웠지만 아직 모으지 않은 객체는 출처를 바꾸지 않는다).
    for (uint32 node = 0; node < archetype_.NodeCount(); ++node) {
        if (adopted[node] == 0 || node >= record_.nodes.Size() || record_.nodes[node].IsNull()) {
            continue;
        }

        auto lifecycle = world_.Objects().InspectLifecycle(world_.Access(), record_.nodes[node]);
        if (!lifecycle || lifecycle.Value() != ObjectLifecycle::Alive) {
            continue;
        }

        if (auto pushed = out_.adopted.TryPushBack(record_.nodes[node]); !pushed) {
            return Fail(pushed.Error());
        }
    }

    // --- J unapplied(다시 spawn했을 때 적용하지 못할 항목 — 고아 칸·타입 버전 다름) ---
    Array<uint8> cellOk(allocator_);
    Array<uint32> cellNode(allocator_);
    Array<TypeLease> addedTypes(allocator_);
    Array<uint8> addedOk(allocator_);
    if (!cellOk.TryResize(merged.addresses.Size()) || !cellNode.TryResize(merged.archetypeNodes) ||
        !addedTypes.TryResize(merged.added.Size()) || !addedOk.TryResize(merged.added.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < merged.archetypeNodes; ++index) {
        auto found = remaining.FindNode(merged.addresses[index]);
        cellOk[index] = found ? 1 : 0;
        cellNode[index] = found ? found.Value() : UnpackLayerNoNode;
    }

    auto typeOf = [&](uint32 address) noexcept -> const TypeLease* {
        if (address <= merged.archetypeNodes) {
            const uint32 node = cellNode[address - 1];
            return node != UnpackLayerNoNode && types.Type(node).IsValid() ? &types.Type(node)
                                                                           : nullptr;
        }

        const TypeLease& lease = addedTypes[address - merged.archetypeNodes - 1];
        return lease.IsValid() ? &lease : nullptr;
    };
    for (usize index = 0; index < merged.added.Size(); ++index) {
        const PrefabAddedNode& node = merged.added[index];
        const uint32 parent = node.parent;
        const bool parentOk =
            parent == 0 ||
            (parent <= merged.archetypeNodes ? cellOk[parent - 1] != 0
                                             : addedOk[parent - merged.archetypeNodes - 1] != 0);
        addedOk[index] = parentOk ? 1 : 0;
        cellOk[merged.archetypeNodes + index] = addedOk[index];
        auto lease =
            AcquirePrefabAddedNodeType(types_, node, parent != 0 ? typeOf(parent) : nullptr);
        if (!lease) {
            return Fail(lease.Error());
        }

        addedTypes[index] = Move(lease.Value());
    }

    auto current = [&](uint32 address) noexcept {
        const TypeLease* lease = typeOf(address);
        if (lease == nullptr) {
            return true;
        }

        const PrefabTypeVersion* row =
            FindPrefabTypeVersion(merged.typeVersions.View(), lease->Schema().id);
        return row == nullptr || row->version == lease->Schema().version;
    };
    auto note = [&](PrefabOverrideEntryKind kind, usize entry) noexcept {
        return record.unapplied.TryPushBack(
            PrefabOverrideEntryRef{kind, static_cast<uint32>(entry)});
    };
    // 주소가 재생성이 잃은 J 노드인지다(c6c2-D3 — 그 값·키는 다시 spawn할 때 적용한다).
    auto lostAt = [&](uint32 address) noexcept {
        if (address <= merged.archetypeNodes) {
            const uint32 node = cellNode[address - 1];
            return node != UnpackLayerNoNode && UnpackLayerSortedHas(record.lostNodes.View(), node);
        }

        return addedLost[address - merged.archetypeNodes - 1] != 0;
    };
    for (usize index = 0; index < merged.values.Size(); ++index) {
        const uint32 address = merged.values[index].address;
        if (cellOk[address - 1] == 0 || !current(address) || lostAt(address)) {
            if (auto pushed = note(PrefabOverrideEntryKind::Value, index); !pushed) {
                return Fail(pushed.Error());
            }
        }
    }

    for (usize index = 0; index < merged.keys.Size(); ++index) {
        const uint32 address = merged.keys[index].address;
        if (cellOk[address - 1] == 0 || !current(address) || lostAt(address)) {
            if (auto pushed = note(PrefabOverrideEntryKind::Key, index); !pushed) {
                return Fail(pushed.Error());
            }
        }
    }

    for (usize index = 0; index < merged.added.Size(); ++index) {
        if (addedOk[index] == 0 || addedLost[index] != 0) {
            if (auto pushed = note(PrefabOverrideEntryKind::Added, index); !pushed) {
                return Fail(pushed.Error());
            }
        }
    }

    for (usize index = 0; index < merged.removed.Size(); ++index) {
        if (cellOk[merged.removed[index] - 1] == 0) {
            if (auto pushed = note(PrefabOverrideEntryKind::Removed, index); !pushed) {
                return Fail(pushed.Error());
            }
        }
    }

    // --- J 항목 ---
    record.instanceGuid = layer.instanceGuid;
    record.key = PrefabInstanceKey(levelOwner_, layer.instanceGuid);
    record.asset = layer.prefab;
    record.resolvedRevision = remaining.ResolvedRevision();
    record.archetype = shared;
    record.level = record_.level;
    record.transform = layer.transform;
    record.attachParent = record_.attachParent;
#if ROCKS_WITH_EDITOR_DATA
    // 풀어낸 안쪽 인스턴스는 바깥 인스턴스의 폴더에 남는다(이름은 비어 에셋 이름을 쓴다).
    record.folderId = record_.folderId;
#endif
    // 잃은 노드 목록이 모자랄 수 있으면 J의 수집도 거부한다(c6c2-D4).
    record.unappliedIncomplete = record_.unappliedIncomplete;
    record.liveActors = static_cast<uint32>(record.actors.Size());
    if (!record.entityFrame.TryAppend(layer.frame.View()) ||
        !out_.remaining.TryAppend(record.actors.View())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    if (auto copied = CopyPrefabOverrideSet(merged, record.overrides); !copied) {
        return Fail(copied.Error());
    }

    PrefabSplitPart part;
    part.record = Move(made.Value());
    part.lease = Move(lease);
    if (!out_.layers.TryReserve(out_.layers.Size() + 1)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    if (auto pushed = out_.parts.TryPushBack(Move(part)); !pushed) {
        return Fail(pushed.Error());
    }

    (void)out_.layers.TryPushBack(layer.node);
    return Result<void>::Success();
}

Result<void> UnpackLayerBuilder::Run() noexcept {
    // 구운 레벨 인스턴스의 배치는 편집기 World에 없다(Docs/Design/WorldStreaming 3.8절 9).
    if (record_.levelInstanceGuid != Guid{}) {
        Log::Error(LogPrefabUnpackLayers,
                   "Prefab {Prefab} instance {Instance} is embedded from a level instance; unpack "
                   "it in its own level",
                   asset_.value, record_.instanceGuid);
        return Fail(ErrorCode::Unsupported);
    }

    auto owner = world_.GetLevelInstanceGuid(record_.level);
    if (!owner) {
        return Fail(owner.Error());
    }

    levelOwner_ = owner.Value();
    if (auto reserved = liveSet_.Reserve(live_.Size()); !reserved) {
        return Fail(reserved.Error());
    }

    for (const ObjectHandle actor : live_) {
        if (auto added = liveSet_.Add(actor); !added) {
            return Fail(added.Error());
        }
    }

    const bool framed = !record_.entityFrame.IsEmpty();
    if (!instanceFrame_.TryAppend(framed ? record_.entityFrame.View()
                                         : Span<const Guid>(&record_.instanceGuid, 1))) {
        return Fail(ErrorCode::OutOfMemory);
    }

    Array<InstancedStruct<>> failed(allocator_);
    if (auto listed = placements_.CollectFailed(record_.level, failed); !listed) {
        return Fail(listed.Error());
    }

    for (const InstancedStruct<>& element : failed) {
        const PrefabPlacement* placement = element.Get<PrefabPlacement>();
        if (placement != nullptr) {
            if (auto pushed = failedGuids_.TryPushBack(placement->instanceGuid); !pushed) {
                return Fail(pushed.Error());
            }
        }
    }

    if (auto read = ReadNodeLayers(); !read) {
        return read;
    }

    if (auto read = ReadChain(); !read) {
        return read;
    }

    for (const PrefabArchetypePath& row : archetype_.Paths()) {
        if (row.path.Size() != 1) {
            continue;
        }

        if (auto built = BuildLayer(row); !built) {
            return built;
        }
    }

    // --- 본문 Actor(live 순 — 어느 J에도 없는 것) ---
    HashSet<ObjectHandle> remaining(allocator_);
    if (auto reserved = remaining.Reserve(out_.remaining.Size()); !reserved) {
        return Fail(reserved.Error());
    }

    for (const ObjectHandle actor : out_.remaining) {
        if (auto added = remaining.Add(actor); !added) {
            return Fail(added.Error());
        }
    }

    for (const ObjectHandle actor : live_) {
        if (!remaining.Contains(actor)) {
            if (auto pushed = out_.body.TryPushBack(actor); !pushed) {
                return Fail(pushed.Error());
            }
        }
    }

    if (out_.droppedEntries != 0) {
        Log::Warning(LogPrefabUnpackLayers,
                     "Prefab {Prefab} instance {Instance} was unpacked one level with {Count} "
                     "nested layer override entries that no longer match their layer; they are "
                     "dropped",
                     asset_.value, record_.instanceGuid, out_.droppedEntries);
    }

    return Result<void>::Success();
}

} // namespace

bool HasPrefabDirectLayers(const PrefabArchetype& archetype) noexcept {
    for (const PrefabArchetypePath& row : archetype.Paths()) {
        if (row.path.Size() == 1) {
            return true;
        }
    }

    return false;
}

Result<void> BuildPrefabUnpackLayers(PrefabLevelPlacements& placements, EditorPackageSet& set,
                                     PrefabInstanceId instance, const PrefabInstanceRecord& record,
                                     Span<const ObjectHandle> live, PrefabUnpackLayers& out,
                                     AssetDiagnostic* failure) noexcept {
    out.parts.Clear();
    out.layers.Clear();
    out.roots.Clear();
    out.adopted.Clear();
    out.body.Clear();
    out.remaining.Clear();
    out.droppedEntries = 0;
    out.droppedLayers = 0;
    if (record.archetype.Get() == nullptr) {
        return UnpackLayerFail<void>(failure, ErrorCode::InvalidArgument, record.asset);
    }

    UnpackLayerBuilder builder(placements, set, instance, record, live, out, failure);
    auto built = builder.Run();
    if (!built) {
        out.parts.Clear();
        out.layers.Clear();
        out.roots.Clear();
        out.adopted.Clear();
        out.body.Clear();
        out.remaining.Clear();
    }

    return built;
}

} // namespace rocks::prefab_editor_detail
