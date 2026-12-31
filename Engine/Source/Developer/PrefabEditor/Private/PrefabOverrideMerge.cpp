#include <PrefabEditor/PrefabOverrideMerge.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabSpawn.h>
#include <Serialization/Record.h>

#include "PrefabOverrideOrder.h"
#include "PrefabOverrideRenumber.h"

// 층 집합 병합이다(Docs/Design/Prefab/17-Pf7cApply.ko.md 16.28.5·16.29.7·16.29.9절).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabMerge{"Prefab"};

// 층 원형에 없는 노드 번호 표지다.
constexpr uint32 MissingLayerNode = NumericLimits<uint32>::Max();

// S_L 원형 칸 주소가 R에서 무엇인지다(16.29.7절 입력 계약의 세 경우).
enum class ApplySlotKind : uint8 {
    // O 원형 칸과 주소가 같다(target = O 번호).
    BaseSlot,
    // O 추가 노드다 — A에서는 원형 노드였다(target = O 추가 index).
    BaseAdded,
    // S_L만 쓰는 layer 노드다(target = layer 노드 번호).
    LayerNode
};

void ClearMergedSet(PrefabOverrideSet& set) noexcept {
    set.addresses.Clear();
    set.archetypeNodes = 0;
    set.values.Clear();
    set.keys.Clear();
    set.added.Clear();
    set.removed.Clear();
    set.typeVersions.Clear();
}

// 병합 한 번의 상태다.
class Merger {
public:
    // subtract면 apply는 빼기 집합 D다(Docs/Design/Prefab/20-Pf7c3Inner.ko.md 16.29.13절 — 덮는
    // 단위를 O에서 버리기만 하고 D 항목은 R에 넣지 않는다).
    Merger(Allocator& allocator, TypeRegistry& types, const PrefabArchetype& layer,
           const PrefabOverrideSet& base, const PrefabOverrideSet& apply, PrefabOverrideSet& out,
           Array<PrefabOverrideIssue>* issues, bool subtract) noexcept
        : allocator_(allocator), types_(types), layer_(layer), base_(base), apply_(apply),
          out_(out), issues_(issues), subtract_(subtract), layerTypes_(allocator),
          baseLayer_(allocator), baseAddedTypes_(allocator), applyKinds_(allocator),
          applyTargets_(allocator), applyAddedTypes_(allocator), layerDead_(allocator),
          baseAddedDead_(allocator), droppedHeads_(allocator), baseMap_(allocator),
          applyMap_(allocator), rToBase_(allocator), keepValues_(allocator), keepKeys_(allocator) {
    }

    Result<void> Run() noexcept;

private:
    // 실패 진단 하나를 붙이고 error로 끝낸다(16.29.7절 — kind·entry는 원인 항목).
    Result<void> Fail(ErrorCode error, AssetDiagnosticCode code, PrefabOverrideEntryKind kind,
                      uint32 entry, const Guid& node) noexcept;
    Result<void> ReadLayer() noexcept;
    // 빼기 집합 모양을 본다(추가 칸 없음·번호 범위 — payload는 보지 않는다).
    Result<void> CheckErase() noexcept;
    Result<void> ResolveBaseAddresses() noexcept;
    Result<void> ResolveApplyAddresses() noexcept;
    Result<void> MarkRemoved() noexcept;
    Result<void> BuildAddresses() noexcept;
    Result<void> CheckApplyAdded() noexcept;
    Result<void> SelectEntries() noexcept;
    // 빼기 집합이 덮는 O 값·key를 버린다(16.29.13절 사이 층 빼기 규칙).
    template <typename ValuesAt, typename KeysAt, typename BaseOf>
    Result<void> SelectErased(ValuesAt& valuesAt, KeysAt& keysAt, BaseOf& baseOf) noexcept;
    Result<void> EmitAdded() noexcept;
    Result<void> EmitEntries() noexcept;
    Result<void> MergeVersions() noexcept;
    Result<void> KeepUsedVersions() noexcept;
    Result<void> MergeRemoved() noexcept;

    // 추가 노드 index의 타입이다(owner는 DeclaredSubobject 소유 노드 타입 — 없으면 null).
    Result<TypeLease> AddedType(const PrefabAddedNode& node, const TypeLease* owner) noexcept;
    // O 번호·S_L 번호의 노드 타입이다(모르면 null — 고아 칸·NestedInstance).
    const TypeLease* BaseType(uint32 address) const noexcept;
    const TypeLease* ApplyType(uint32 address) const noexcept;
    bool BaseAddressDead(uint32 address) const noexcept;
    bool ApplyAddressDead(uint32 address) const noexcept;
    Guid ApplyNode(uint32 address) const noexcept;

    // 값 payload·추가 record의 참조 번호를 map으로 다시 쓴다(16.29.9절). 믿을 수 없으면
    // NeedsReview로 실패한다.
    Result<void> RewriteValue(PrefabValueOverride& value, const TypeLease* lease,
                              Span<const uint32> map, const PrefabOverrideSet& source,
                              PrefabOverrideEntryKind kind, uint32 entry,
                              const Guid& node) noexcept;
    Result<void> RewriteRecord(Array<uint8>& record, Span<const uint8> original,
                               Span<const uint32> map, uint32 entry, const Guid& node) noexcept;
    // 믿을 수 없는 자리에 바뀔 번호가 있는 항목의 NeedsReview 실패다.
    Result<void> Unsafe(PrefabOverrideEntryKind kind, uint32 entry, const Guid& node) noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    const PrefabArchetype& layer_;
    const PrefabOverrideSet& base_;
    const PrefabOverrideSet& apply_;
    PrefabOverrideSet& out_;
    Array<PrefabOverrideIssue>* issues_;
    bool subtract_ = false;

    // layer NodeTable과 노드 타입이다(NodeTable 순서).
    prefab_editor_detail::PrefabNodeTypeTable layerTypes_;
    // O 원형 칸마다 layer 노드 번호다(없으면 MissingLayerNode — 고아 칸).
    Array<uint32> baseLayer_;
    // O 추가 노드 타입이다(모르면 빈 lease).
    Array<TypeLease> baseAddedTypes_;
    // S_L 원형 칸마다 갈래와 대상이다.
    Array<ApplySlotKind> applyKinds_;
    Array<uint32> applyTargets_;
    Array<TypeLease> applyAddedTypes_;
    // 지운 layer 노드(Outer 자손 포함)다.
    Array<uint8> layerDead_;
    // 버린 O 추가 노드(자손 포함)다.
    Array<uint8> baseAddedDead_;
    // 버린 O 추가 중첩 G다(경로 머리가 G인 칸은 그 층 노드다).
    Array<Guid> droppedHeads_;
    // O 번호 → R 번호, S_L 번호 → R 번호(0 = 버림), R 번호 → O 번호(0 = O에 없음)다.
    Array<uint32> baseMap_;
    Array<uint32> applyMap_;
    Array<uint32> rToBase_;
    bool baseIdentity_ = true;
    // 남기는 O 값·key다.
    Array<uint8> keepValues_;
    Array<uint8> keepKeys_;
    // S_L만 쓰는 layer 주소 수다.
    uint32 layerOnly_ = 0;
};

Result<void> Merger::Fail(ErrorCode error, AssetDiagnosticCode code, PrefabOverrideEntryKind kind,
                          uint32 entry, const Guid& node) noexcept {
    if (issues_ != nullptr) {
        PrefabOverrideIssue issue;
        issue.code = code;
        issue.kind = kind;
        issue.entry = entry;
        issue.node = node;
        issue.path = PrefabIssueNoPath;
        if (!issues_->TryPushBack(issue)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Failure(error);
}

Result<void> Merger::Run() noexcept {
    AssetDiagnostic failure;
    if (auto valid =
            ValidatePrefabOverrideSet(allocator_, base_, PrefabOverrideSource::Caller, &failure);
        !valid) {
        Log::Error(LogPrefabMerge, "Prefab merge: the layer override set is invalid ({Code})",
                   static_cast<uint32>(failure.code));
        return Fail(valid.Error(), failure.code, PrefabOverrideEntryKind::Value,
                    PrefabOverrideBodyEntry, Guid{});
    }

    if (subtract_) {
        if (auto checked = CheckErase(); !checked) {
            return checked;
        }
    } else if (auto valid = ValidatePrefabOverrideSet(allocator_, apply_,
                                                      PrefabOverrideSource::Caller, &failure);
               !valid) {
        Log::Error(LogPrefabMerge, "Prefab merge: the applied override set is invalid ({Code})",
                   static_cast<uint32>(failure.code));
        return Fail(valid.Error(), failure.code, PrefabOverrideEntryKind::Value,
                    PrefabOverrideBodyEntry, Guid{});
    }

    if (auto read = ReadLayer(); !read) {
        return read;
    }

    if (auto resolved = ResolveBaseAddresses(); !resolved) {
        return resolved;
    }

    if (auto resolved = ResolveApplyAddresses(); !resolved) {
        return resolved;
    }

    if (auto marked = MarkRemoved(); !marked) {
        return marked;
    }

    if (auto built = BuildAddresses(); !built) {
        return built;
    }

    if (!subtract_) {
        if (auto checked = CheckApplyAdded(); !checked) {
            return checked;
        }
    }

    if (auto selected = SelectEntries(); !selected) {
        return selected;
    }

    if (auto emitted = EmitAdded(); !emitted) {
        return emitted;
    }

    if (auto emitted = EmitEntries(); !emitted) {
        return emitted;
    }

    if (auto merged = MergeVersions(); !merged) {
        return merged;
    }

    if (auto merged = MergeRemoved(); !merged) {
        return merged;
    }

    out_.values.Sort(prefab_editor_detail::ValueOverrideLess);
    out_.keys.Sort(prefab_editor_detail::KeyOverrideLess);
    if (auto valid =
            ValidatePrefabOverrideSet(allocator_, out_, PrefabOverrideSource::Caller, &failure);
        !valid) {
        Log::Error(LogPrefabMerge, "Prefab merge: the merged override set is invalid ({Code})",
                   static_cast<uint32>(failure.code));
        return Fail(valid.Error(), failure.code, PrefabOverrideEntryKind::Value,
                    PrefabOverrideBodyEntry, Guid{});
    }

    return Result<void>::Success();
}

Result<void> Merger::CheckErase() noexcept {
    const auto bad = [&](const char* what) noexcept {
        Log::Error(LogPrefabMerge, "Prefab subtract: the erase set is malformed: {What}",
                   StringView(what));
        return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid,
                    PrefabOverrideEntryKind::Value, PrefabOverrideBodyEntry, Guid{});
    };
    const uint32 count = static_cast<uint32>(apply_.addresses.Size());
    if (!apply_.added.IsEmpty() || apply_.archetypeNodes != count) {
        return bad("it holds added nodes");
    }

    for (const PrefabValueOverride& value : apply_.values) {
        if (value.address == 0 || value.address > count || value.path.IsEmpty()) {
            return bad("a value has no node or no path");
        }
    }

    for (const PrefabKeyOverride& key : apply_.keys) {
        if (key.address == 0 || key.address > count || key.path.IsEmpty()) {
            return bad("a key has no node or no path");
        }
    }

    for (const uint32 address : apply_.removed) {
        if (address == 0 || address > count) {
            return bad("a removed node is outside the address table");
        }
    }

    return Result<void>::Success();
}

Result<void> Merger::ReadLayer() noexcept {
    if (auto read = layerTypes_.Read(types_, layer_); !read) {
        Log::Error(LogPrefabMerge, "Prefab merge: the layer archetype node types are not usable");
        return read;
    }

    if (!layerDead_.TryResize(layerTypes_.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < layerTypes_.Size(); ++node) {
        layerDead_[node] = 0;
    }

    return Result<void>::Success();
}

Result<TypeLease> Merger::AddedType(const PrefabAddedNode& node, const TypeLease* owner) noexcept {
    return prefab_editor_detail::AcquirePrefabAddedNodeType(types_, node, owner);
}

Result<void> Merger::ResolveBaseAddresses() noexcept {
    if (!baseLayer_.TryResize(base_.archetypeNodes) ||
        !baseAddedTypes_.TryResize(base_.added.Size()) ||
        !baseAddedDead_.TryResize(base_.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < base_.archetypeNodes; ++index) {
        auto found = layer_.FindNode(base_.addresses[index]);
        if (!found && found.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(found.Error());
        }

        baseLayer_[index] = found ? found.Value() : MissingLayerNode;
    }

    for (usize index = 0; index < base_.added.Size(); ++index) {
        baseAddedDead_[index] = 0;
        const PrefabAddedNode& node = base_.added[index];
        auto lease = AddedType(node, node.parent != 0 ? BaseType(node.parent) : nullptr);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        baseAddedTypes_[index] = Move(lease.Value());
    }

    return Result<void>::Success();
}

Result<void> Merger::ResolveApplyAddresses() noexcept {
    // O 원형 칸은 주소 Entity(경로, NodeGuid)로, O 추가 노드는 NodeGuid로 찾는다.
    HashMap<Guid, uint32> slots(allocator_);
    HashMap<Guid, uint32> added(allocator_);
    for (uint32 index = 0; index < base_.archetypeNodes; ++index) {
        const PrefabNodeAddress& address = base_.addresses[index];
        if (!slots.Insert(DerivePrefabAddressEntity(address.instancePath.View(), address.node),
                          index + 1)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (uint32 index = 0; index < base_.added.Size(); ++index) {
        if (!added.Insert(base_.addresses[base_.archetypeNodes + index].node, index)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (!applyKinds_.TryResize(apply_.archetypeNodes) ||
        !applyTargets_.TryResize(apply_.archetypeNodes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < apply_.archetypeNodes; ++index) {
        const PrefabNodeAddress& address = apply_.addresses[index];
        if (const uint32* slot =
                slots.Find(DerivePrefabAddressEntity(address.instancePath.View(), address.node))) {
            applyKinds_[index] = ApplySlotKind::BaseSlot;
            applyTargets_[index] = *slot;
            continue;
        }

        if (address.instancePath.IsEmpty()) {
            if (const uint32* node = added.Find(address.node)) {
                applyKinds_[index] = ApplySlotKind::BaseAdded;
                applyTargets_[index] = *node;
                continue;
            }
        }

        auto found = layer_.FindNode(address);
        if (!found) {
            if (found.Error() != ErrorCode::NotFound) {
                return Result<void>::Failure(found.Error());
            }

            Log::Error(LogPrefabMerge,
                       "Prefab merge: applied address {Node} is neither a layer node nor a node of "
                       "the layer override set",
                       address.node);
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid,
                        PrefabOverrideEntryKind::Value, PrefabOverrideBodyEntry, address.node);
        }

        applyKinds_[index] = ApplySlotKind::LayerNode;
        applyTargets_[index] = found.Value();
    }

    if (!applyAddedTypes_.TryResize(apply_.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < apply_.added.Size(); ++index) {
        const PrefabAddedNode& node = apply_.added[index];
        auto lease = AddedType(node, node.parent != 0 ? ApplyType(node.parent) : nullptr);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        applyAddedTypes_[index] = Move(lease.Value());
    }

    return Result<void>::Success();
}

const TypeLease* Merger::BaseType(uint32 address) const noexcept {
    if (address == 0 || address > base_.addresses.Size()) {
        return nullptr;
    }

    if (address <= base_.archetypeNodes) {
        const uint32 node = baseLayer_[address - 1];
        return node != MissingLayerNode ? &layerTypes_.Type(node) : nullptr;
    }

    const TypeLease& lease = baseAddedTypes_[address - base_.archetypeNodes - 1];
    return lease.IsValid() ? &lease : nullptr;
}

const TypeLease* Merger::ApplyType(uint32 address) const noexcept {
    if (address == 0 || address > apply_.addresses.Size()) {
        return nullptr;
    }

    if (address > apply_.archetypeNodes) {
        const TypeLease& lease = applyAddedTypes_[address - apply_.archetypeNodes - 1];
        return lease.IsValid() ? &lease : nullptr;
    }

    const uint32 target = applyTargets_[address - 1];
    switch (applyKinds_[address - 1]) {
    case ApplySlotKind::BaseSlot:
        return BaseType(target);
    case ApplySlotKind::BaseAdded:
        return BaseType(base_.archetypeNodes + target + 1);
    case ApplySlotKind::LayerNode:
        return &layerTypes_.Type(target);
    }

    return nullptr;
}

Guid Merger::ApplyNode(uint32 address) const noexcept {
    return address != 0 && address <= apply_.addresses.Size() ? apply_.addresses[address - 1].node
                                                              : Guid{};
}

Result<void> Merger::MarkRemoved() noexcept {
    // 1. S_L 삭제: layer 노드는 표지, O 추가 노드는 버림(NestedInstance면 그 층 머리).
    for (const uint32 address : apply_.removed) {
        const uint32 target = applyTargets_[address - 1];
        switch (applyKinds_[address - 1]) {
        case ApplySlotKind::BaseSlot:
            if (baseLayer_[target - 1] != MissingLayerNode) {
                layerDead_[baseLayer_[target - 1]] = 1;
            }

            break;
        case ApplySlotKind::BaseAdded:
            baseAddedDead_[target] = 1;
            if (base_.added[target].kind == PrefabAddedNodeKind::NestedInstance &&
                !droppedHeads_.TryPushBack(base_.addresses[base_.archetypeNodes + target].node)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            break;
        case ApplySlotKind::LayerNode:
            layerDead_[target] = 1;
            break;
        }
    }

    // 2. 버린 추가 중첩 층의 노드와 Outer 자손(NodeTable — outer는 앞 노드다).
    const Span<const PrefabArchetypePath> paths = layer_.Paths();
    for (usize node = 0; node < layerTypes_.Size(); ++node) {
        const Span<const Guid> path = paths[layer_.NodePaths()[node]].path.View();
        if (!path.IsEmpty()) {
            for (const Guid& head : droppedHeads_) {
                if (path[0] == head) {
                    layerDead_[node] = 1;
                }
            }
        }

        const uint32 outer = layerTypes_.Table()[node].outer;
        if (outer != 0 && layerDead_[outer - 1] != 0) {
            layerDead_[node] = 1;
        }
    }

    // 3. 지운 노드 아래 O 추가 노드와 그 자손(부모는 앞 주소다).
    for (usize index = 0; index < base_.added.Size(); ++index) {
        const uint32 parent = base_.added[index].parent;
        if (parent != 0 && BaseAddressDead(parent)) {
            baseAddedDead_[index] = 1;
        }
    }

    return Result<void>::Success();
}

bool Merger::BaseAddressDead(uint32 address) const noexcept {
    if (address > base_.archetypeNodes) {
        return baseAddedDead_[address - base_.archetypeNodes - 1] != 0;
    }

    const uint32 node = baseLayer_[address - 1];
    if (node != MissingLayerNode) {
        return layerDead_[node] != 0;
    }

    // 고아 칸은 버린 추가 중첩 층 머리 아래일 때만 지운 칸이다.
    const Span<const Guid> path = base_.addresses[address - 1].instancePath.View();
    if (!path.IsEmpty()) {
        for (const Guid& head : droppedHeads_) {
            if (path[0] == head) {
                return true;
            }
        }
    }

    return false;
}

bool Merger::ApplyAddressDead(uint32 address) const noexcept {
    if (address > apply_.archetypeNodes) {
        return false;
    }

    const uint32 target = applyTargets_[address - 1];
    switch (applyKinds_[address - 1]) {
    case ApplySlotKind::BaseSlot:
        return BaseAddressDead(target);
    case ApplySlotKind::BaseAdded:
        return baseAddedDead_[target] != 0;
    case ApplySlotKind::LayerNode:
        return layerDead_[target] != 0;
    }

    return false;
}

Result<void> Merger::BuildAddresses() noexcept {
    Allocator& setAllocator = out_.addresses.GetAllocator();
    auto copyAddress = [&](const PrefabNodeAddress& address) noexcept {
        PrefabNodeAddress copy(setAllocator);
        copy.node = address.node;
        return copy.instancePath.TryAppend(address.instancePath.View()) &&
               out_.addresses.TryPushBack(Move(copy));
    };

    if (!baseMap_.TryResize(base_.addresses.Size()) ||
        !applyMap_.TryResize(apply_.addresses.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // R = O 원형 칸 → S_L만 쓰는 layer 주소 → 남은 O 추가 노드 → S_L 추가 노드(16.29.7절).
    for (uint32 index = 0; index < base_.archetypeNodes; ++index) {
        if (!copyAddress(base_.addresses[index])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        baseMap_[index] = index + 1;
    }

    for (uint32 index = 0; index < apply_.archetypeNodes; ++index) {
        // 빼기는 O에 없는 주소를 R에 더하지 않는다(그 주소에는 뺄 O 항목도 없다).
        if (applyKinds_[index] != ApplySlotKind::LayerNode || subtract_) {
            applyMap_[index] = 0;
            continue;
        }

        if (!copyAddress(apply_.addresses[index])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        applyMap_[index] = static_cast<uint32>(out_.addresses.Size());
        ++layerOnly_;
    }

    out_.archetypeNodes = static_cast<uint32>(out_.addresses.Size());
    for (uint32 index = 0; index < base_.added.Size(); ++index) {
        const uint32 number = base_.archetypeNodes + index + 1;
        if (baseAddedDead_[index] != 0) {
            baseMap_[number - 1] = 0;
            baseIdentity_ = false;
            continue;
        }

        if (!copyAddress(base_.addresses[number - 1])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        baseMap_[number - 1] = static_cast<uint32>(out_.addresses.Size());
    }

    baseIdentity_ = baseIdentity_ && layerOnly_ == 0;
    for (uint32 index = 0; index < apply_.archetypeNodes; ++index) {
        const uint32 target = applyTargets_[index];
        if (applyKinds_[index] == ApplySlotKind::BaseSlot) {
            applyMap_[index] = target;
        } else if (applyKinds_[index] == ApplySlotKind::BaseAdded) {
            applyMap_[index] = baseMap_[base_.archetypeNodes + target];
        }
    }

    for (uint32 index = 0; index < apply_.added.Size(); ++index) {
        const uint32 number = apply_.archetypeNodes + index + 1;
        if (!copyAddress(apply_.addresses[number - 1])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        applyMap_[number - 1] = static_cast<uint32>(out_.addresses.Size());
    }

    if (!rToBase_.TryResize(out_.addresses.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& number : rToBase_) {
        number = 0;
    }

    for (uint32 index = 0; index < base_.addresses.Size(); ++index) {
        if (baseMap_[index] != 0) {
            rToBase_[baseMap_[index] - 1] = index + 1;
        }
    }

    return Result<void>::Success();
}

Result<void> Merger::CheckApplyAdded() noexcept {
    // S_L 추가 NodeGuid는 남은 O 추가 NodeGuid와 겹치지 않는다(같은 인스턴스 안 NodeGuid는 유일).
    // O 빈 경로 원형 칸(고아 포함)과 layer 빈 경로 노드도 같은 주소라 겹친다.
    HashMap<Guid, uint32> kept(allocator_);
    HashMap<Guid, uint32> slots(allocator_);
    for (uint32 index = 0; index < base_.added.Size(); ++index) {
        if (baseAddedDead_[index] == 0 &&
            !kept.Insert(base_.addresses[base_.archetypeNodes + index].node, index)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (uint32 index = 0; index < base_.archetypeNodes; ++index) {
        if (base_.addresses[index].instancePath.IsEmpty() &&
            !slots.Insert(base_.addresses[index].node, index)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (uint32 index = 0; index < apply_.added.Size(); ++index) {
        const Guid& node = apply_.addresses[apply_.archetypeNodes + index].node;
        auto layerNode = layer_.FindNode(Span<const Guid>{}, node);
        if (!layerNode && layerNode.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(layerNode.Error());
        }

        if (kept.Contains(node) || slots.Contains(node) || layerNode) {
            Log::Error(LogPrefabMerge,
                       "Prefab merge: applied added node {Node} has the id of a node the layer "
                       "already holds",
                       node);
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                        PrefabOverrideEntryKind::Added, index, node);
        }

        const uint32 parent = apply_.added[index].parent;
        if (parent != 0 && (applyMap_[parent - 1] == 0 || ApplyAddressDead(parent))) {
            Log::Error(LogPrefabMerge,
                       "Prefab merge: applied added node {Node} is under a node the same set "
                       "removes",
                       node);
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid,
                        PrefabOverrideEntryKind::Added, index, node);
        }
    }

    return Result<void>::Success();
}

Result<void> Merger::SelectEntries() noexcept {
    using prefab_editor_detail::OverridePathStartsWith;
    using prefab_editor_detail::OverrideSamePath;
    if (!keepValues_.TryResize(base_.values.Size()) || !keepKeys_.TryResize(base_.keys.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < base_.values.Size(); ++index) {
        keepValues_[index] = BaseAddressDead(base_.values[index].address) ? 0 : 1;
    }

    for (usize index = 0; index < base_.keys.Size(); ++index) {
        keepKeys_[index] = BaseAddressDead(base_.keys[index].address) ? 0 : 1;
    }

    // O 항목은 주소 순이다 — R 주소의 O 번호로 그 주소 범위를 찾는다.
    auto valuesAt = [&](uint32 address, usize& first, usize& last) noexcept {
        first = algo::LowerBound(base_.values.View(), address,
                                 [](const PrefabValueOverride& value, uint32 wanted) noexcept {
                                     return value.address < wanted;
                                 });
        last = first;
        while (last < base_.values.Size() && base_.values[last].address == address) {
            ++last;
        }
    };
    auto keysAt = [&](uint32 address, usize& first, usize& last) noexcept {
        first = algo::LowerBound(base_.keys.View(), address,
                                 [](const PrefabKeyOverride& key, uint32 wanted) noexcept {
                                     return key.address < wanted;
                                 });
        last = first;
        while (last < base_.keys.Size() && base_.keys[last].address == address) {
            ++last;
        }
    };
    auto baseOf = [&](uint32 applyAddress) noexcept {
        const uint32 r = applyMap_[applyAddress - 1];
        return r != 0 ? rToBase_[r - 1] : 0;
    };
    auto mixed = [&](PrefabOverrideEntryKind kind, uint32 entry, uint32 address) noexcept {
        Log::Error(LogPrefabMerge,
                   "Prefab merge: node {Node} mixes a whole value and map keys on one field; "
                   "re-save the layer first",
                   ApplyNode(address));
        return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverrideNeedsReview,
                    kind, entry, ApplyNode(address));
    };

    if (subtract_) {
        return SelectErased(valuesAt, keysAt, baseOf);
    }

    for (uint32 index = 0; index < apply_.values.Size(); ++index) {
        const PrefabValueOverride& value = apply_.values[index];
        if (ApplyAddressDead(value.address) || applyMap_[value.address - 1] == 0) {
            Log::Error(LogPrefabMerge, "Prefab merge: applied value targets removed node {Node}",
                       ApplyNode(value.address));
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid,
                        PrefabOverrideEntryKind::Value, index, ApplyNode(value.address));
        }

        const uint32 address = baseOf(value.address);
        if (address == 0) {
            continue;
        }

        usize first = 0;
        usize last = 0;
        valuesAt(address, first, last);
        for (usize at = first; at < last; ++at) {
            const Span<const Guid> path = base_.values[at].path.View();
            if (OverridePathStartsWith(path, value.path.View()) ||
                OverridePathStartsWith(value.path.View(), path)) {
                keepValues_[at] = 0;
            }
        }

        keysAt(address, first, last);
        for (usize at = first; at < last; ++at) {
            const Span<const Guid> path = base_.keys[at].path.View();
            if (OverrideSamePath(path, value.path.View())) {
                return mixed(PrefabOverrideEntryKind::Value, index, value.address);
            }

            if (OverridePathStartsWith(path, value.path.View())) {
                keepKeys_[at] = 0;
            }
        }
    }

    for (uint32 index = 0; index < apply_.keys.Size(); ++index) {
        const PrefabKeyOverride& key = apply_.keys[index];
        if (ApplyAddressDead(key.address) || applyMap_[key.address - 1] == 0) {
            Log::Error(LogPrefabMerge, "Prefab merge: applied key targets removed node {Node}",
                       ApplyNode(key.address));
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverridePathInvalid,
                        PrefabOverrideEntryKind::Key, index, ApplyNode(key.address));
        }

        const uint32 address = baseOf(key.address);
        if (address == 0) {
            continue;
        }

        usize first = 0;
        usize last = 0;
        valuesAt(address, first, last);
        for (usize at = first; at < last; ++at) {
            if (keepValues_[at] != 0 &&
                OverridePathStartsWith(key.path.View(), base_.values[at].path.View())) {
                return mixed(PrefabOverrideEntryKind::Key, index, key.address);
            }
        }

        keysAt(address, first, last);
        for (usize at = first; at < last; ++at) {
            const PrefabKeyOverride& held = base_.keys[at];
            if (held.keyKind == key.keyKind &&
                OverrideSamePath(held.path.View(), key.path.View()) &&
                !prefab_editor_detail::OverrideBytesLess(held.key.View(), key.key.View()) &&
                !prefab_editor_detail::OverrideBytesLess(key.key.View(), held.key.View())) {
                keepKeys_[at] = 0;
            }
        }
    }

    return Result<void>::Success();
}

template <typename ValuesAt, typename KeysAt, typename BaseOf>
Result<void> Merger::SelectErased(ValuesAt& valuesAt, KeysAt& keysAt, BaseOf& baseOf) noexcept {
    using prefab_editor_detail::OverridePathStartsWith;
    using prefab_editor_detail::OverrideSamePath;
    const auto review = [&](PrefabOverrideEntryKind kind, uint32 entry, uint32 address,
                            const char* what) noexcept {
        Log::Error(LogPrefabMerge,
                   "Prefab subtract: node {Node} {What}; re-save the intermediate prefab first",
                   ApplyNode(address), StringView(what));
        return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverrideNeedsReview,
                    kind, entry, ApplyNode(address));
    };

    for (uint32 index = 0; index < apply_.values.Size(); ++index) {
        const PrefabValueOverride& value = apply_.values[index];
        // 지운 노드·O에 없는 주소에는 뺄 항목이 없다(지운 노드 아래는 삭제 규칙이 버렸다).
        if (ApplyAddressDead(value.address) || applyMap_[value.address - 1] == 0) {
            continue;
        }

        const uint32 address = baseOf(value.address);
        if (address == 0) {
            continue;
        }

        usize first = 0;
        usize last = 0;
        valuesAt(address, first, last);
        for (usize at = first; at < last; ++at) {
            const Span<const Guid> path = base_.values[at].path.View();
            if (OverridePathStartsWith(path, value.path.View())) {
                keepValues_[at] = 0;
            } else if (OverridePathStartsWith(value.path.View(), path)) {
                // O가 더 큰 단위를 쥐었다 — 버리면 사이 층의 다른 필드까지 잃는다.
                return review(PrefabOverrideEntryKind::Value, index, value.address,
                              "holds a value enclosing an erased unit");
            }
        }

        keysAt(address, first, last);
        for (usize at = first; at < last; ++at) {
            if (OverridePathStartsWith(base_.keys[at].path.View(), value.path.View())) {
                keepKeys_[at] = 0;
            }
        }
    }

    for (uint32 index = 0; index < apply_.keys.Size(); ++index) {
        const PrefabKeyOverride& key = apply_.keys[index];
        if (ApplyAddressDead(key.address) || applyMap_[key.address - 1] == 0) {
            continue;
        }

        const uint32 address = baseOf(key.address);
        if (address == 0) {
            continue;
        }

        usize first = 0;
        usize last = 0;
        valuesAt(address, first, last);
        for (usize at = first; at < last; ++at) {
            if (keepValues_[at] != 0 &&
                OverridePathStartsWith(key.path.View(), base_.values[at].path.View())) {
                return review(PrefabOverrideEntryKind::Key, index, key.address,
                              "mixes a whole value and map keys on one field");
            }
        }

        keysAt(address, first, last);
        for (usize at = first; at < last; ++at) {
            const PrefabKeyOverride& held = base_.keys[at];
            if (held.keyKind == key.keyKind &&
                OverrideSamePath(held.path.View(), key.path.View()) &&
                !prefab_editor_detail::OverrideBytesLess(held.key.View(), key.key.View()) &&
                !prefab_editor_detail::OverrideBytesLess(key.key.View(), held.key.View())) {
                keepKeys_[at] = 0;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> Merger::Unsafe(PrefabOverrideEntryKind kind, uint32 entry, const Guid& node) noexcept {
    Log::Error(LogPrefabMerge,
               "Prefab merge: references in an override of node {Node} cannot be renumbered "
               "safely; re-save the layer first",
               node);
    return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverrideNeedsReview, kind,
                entry, node);
}

Result<void> Merger::RewriteValue(PrefabValueOverride& value, const TypeLease* lease,
                                  Span<const uint32> map, const PrefabOverrideSet& source,
                                  PrefabOverrideEntryKind kind, uint32 entry,
                                  const Guid& node) noexcept {
    auto safe = prefab_editor_detail::RenumberPrefabValueReferences(
        allocator_, types_, value, lease, source.typeVersions.View(), map);
    if (!safe) {
        return Result<void>::Failure(safe.Error());
    }

    return safe.Value() ? Result<void>::Success() : Unsafe(kind, entry, node);
}

Result<void> Merger::RewriteRecord(Array<uint8>& record, Span<const uint8> original,
                                   Span<const uint32> map, uint32 entry,
                                   const Guid& node) noexcept {
    auto safe = prefab_editor_detail::RenumberPrefabRecordReferences(allocator_, types_, record,
                                                                     original, map);
    if (!safe) {
        return Result<void>::Failure(safe.Error());
    }

    return safe.Value() ? Result<void>::Success()
                        : Unsafe(PrefabOverrideEntryKind::Added, entry, node);
}

Result<void> Merger::EmitAdded() noexcept {
    Allocator& setAllocator = out_.addresses.GetAllocator();
    auto copyNode = [&](const PrefabAddedNode& node, uint32 parent,
                        PrefabAddedNode& copy) noexcept {
        copy.kind = node.kind;
        copy.parent = parent;
        copy.subobject = node.subobject;
        copy.type = node.type;
        copy.name = node.name;
        copy.schemaVersion = node.schemaVersion;
        copy.transform = node.transform;
        return copy.record.TryAppend(node.record.View()) && copy.prefab.TryAssign(node.prefab);
    };

    for (uint32 index = 0; index < base_.added.Size(); ++index) {
        if (baseAddedDead_[index] != 0) {
            continue;
        }

        const PrefabAddedNode& node = base_.added[index];
        PrefabAddedNode copy(setAllocator);
        if (!copyNode(node, node.parent != 0 ? baseMap_[node.parent - 1] : 0, copy)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (!baseIdentity_) {
            if (auto rewritten =
                    RewriteRecord(copy.record, node.record.View(), baseMap_.View(), index,
                                  base_.addresses[base_.archetypeNodes + index].node);
                !rewritten) {
                return rewritten;
            }
        }

        if (!out_.added.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (uint32 index = 0; index < apply_.added.Size(); ++index) {
        const PrefabAddedNode& node = apply_.added[index];
        PrefabAddedNode copy(setAllocator);
        if (!copyNode(node, node.parent != 0 ? applyMap_[node.parent - 1] : 0, copy)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto rewritten = RewriteRecord(copy.record, node.record.View(), applyMap_.View(), index,
                                           apply_.addresses[apply_.archetypeNodes + index].node);
            !rewritten) {
            return rewritten;
        }

        if (!out_.added.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> Merger::EmitEntries() noexcept {
    Allocator& setAllocator = out_.addresses.GetAllocator();
    auto copyValue = [&](const PrefabValueOverride& value, uint32 address,
                         PrefabValueOverride& copy) noexcept {
        copy.address = address;
        copy.wireType = value.wireType;
        return copy.path.TryAppend(value.path.View()) &&
               copy.payload.TryAppend(value.payload.View());
    };
    auto copyKey = [&](const PrefabKeyOverride& key, uint32 address) noexcept {
        PrefabKeyOverride copy(setAllocator);
        copy.address = address;
        copy.keyKind = key.keyKind;
        copy.removed = key.removed;
        copy.valueWireType = key.valueWireType;
        // key 항목 값은 참조를 담지 않는다(IsPrefabKeyedMapValueKind — 16.6절) — byte 그대로다.
        return copy.path.TryAppend(key.path.View()) && copy.key.TryAppend(key.key.View()) &&
               copy.value.TryAppend(key.value.View()) && out_.keys.TryPushBack(Move(copy));
    };

    for (uint32 index = 0; index < base_.values.Size(); ++index) {
        if (keepValues_[index] == 0) {
            continue;
        }

        const PrefabValueOverride& value = base_.values[index];
        PrefabValueOverride copy(setAllocator);
        if (!copyValue(value, baseMap_[value.address - 1], copy)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (!baseIdentity_) {
            if (auto rewritten = RewriteValue(copy, BaseType(value.address), baseMap_.View(), base_,
                                              PrefabOverrideEntryKind::Value, index,
                                              base_.addresses[value.address - 1].node);
                !rewritten) {
                return rewritten;
            }
        }

        if (!out_.values.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (uint32 index = 0; index < apply_.values.Size() && !subtract_; ++index) {
        const PrefabValueOverride& value = apply_.values[index];
        PrefabValueOverride copy(setAllocator);
        if (!copyValue(value, applyMap_[value.address - 1], copy)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto rewritten =
                RewriteValue(copy, ApplyType(value.address), applyMap_.View(), apply_,
                             PrefabOverrideEntryKind::Value, index, ApplyNode(value.address));
            !rewritten) {
            return rewritten;
        }

        if (!out_.values.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (uint32 index = 0; index < base_.keys.Size(); ++index) {
        if (keepKeys_[index] != 0 &&
            !copyKey(base_.keys[index], baseMap_[base_.keys[index].address - 1])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const PrefabKeyOverride& key : apply_.keys) {
        if (subtract_) {
            break;
        }

        if (!copyKey(key, applyMap_[key.address - 1])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> Merger::KeepUsedVersions() noexcept {
    // 수집은 값·key를 둔 노드의 타입 행만 쓴다 — 남긴 O 값·key 노드의 타입 행만 둔다. 타입을 모르는
    // 칸(원형에 없는 고아 칸)의 항목이 남았으면 그 행을 가릴 수 없어 O 행을 모두 둔다.
    Array<Guid> used(allocator_);
    bool unknown = false;
    const auto note = [&](uint32 address) noexcept {
        const TypeLease* lease = BaseType(address);
        if (lease == nullptr) {
            unknown = true;
            return true;
        }

        const Guid type = lease->Schema().id;
        for (const Guid& seen : used) {
            if (seen == type) {
                return true;
            }
        }

        return static_cast<bool>(used.TryPushBack(type));
    };
    for (usize index = 0; index < base_.values.Size(); ++index) {
        if (keepValues_[index] != 0 && !note(base_.values[index].address)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (usize index = 0; index < base_.keys.Size(); ++index) {
        if (keepKeys_[index] != 0 && !note(base_.keys[index].address)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const PrefabTypeVersion& row : base_.typeVersions) {
        bool keep = unknown;
        for (usize index = 0; index < used.Size() && !keep; ++index) {
            keep = used[index] == row.type;
        }

        if (keep && !out_.typeVersions.TryPushBack(row)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> Merger::MergeVersions() noexcept {
    if (subtract_) {
        return KeepUsedVersions();
    }

    // 두 표는 타입 순·중복 없음(검증) — 합치며 같은 타입의 버전이 다르면 실패한다.
    usize left = 0;
    usize right = 0;
    while (left < base_.typeVersions.Size() || right < apply_.typeVersions.Size()) {
        PrefabTypeVersion row;
        if (right == apply_.typeVersions.Size() ||
            (left < base_.typeVersions.Size() &&
             GuidLess(base_.typeVersions[left].type, apply_.typeVersions[right].type))) {
            row = base_.typeVersions[left++];
        } else if (left == base_.typeVersions.Size() ||
                   GuidLess(apply_.typeVersions[right].type, base_.typeVersions[left].type)) {
            row = apply_.typeVersions[right++];
        } else {
            if (base_.typeVersions[left].version != apply_.typeVersions[right].version) {
                Log::Error(LogPrefabMerge,
                           "Prefab merge: type {Type} has version {Old} in the layer and {New} in "
                           "the applied changes; re-save the layer first",
                           apply_.typeVersions[right].type, base_.typeVersions[left].version,
                           apply_.typeVersions[right].version);
                return Fail(ErrorCode::InvalidArgument,
                            AssetDiagnosticCode::PrefabOverrideNeedsReview,
                            PrefabOverrideEntryKind::Value, PrefabOverrideBodyEntry, Guid{});
            }

            row = apply_.typeVersions[right++];
            ++left;
        }

        if (!out_.typeVersions.TryPushBack(row)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> Merger::MergeRemoved() noexcept {
    if (!out_.removed.TryAppend(base_.removed.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint32 address : apply_.removed) {
        // 빼기는 삭제를 더하지 않는다(목표가 지웠다). O 추가 노드 삭제는 그 노드를 버렸다(R
        // removed는 원형 칸만).
        if (subtract_ || applyKinds_[address - 1] == ApplySlotKind::BaseAdded) {
            continue;
        }

        if (!out_.removed.TryPushBack(applyMap_[address - 1])) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    out_.removed.Sort();
    usize kept = 0;
    for (usize index = 0; index < out_.removed.Size(); ++index) {
        if (kept == 0 || out_.removed[kept - 1] != out_.removed[index]) {
            out_.removed[kept++] = out_.removed[index];
        }
    }

    (void)out_.removed.TryResize(kept);
    return Result<void>::Success();
}

// 층 원형에 주소 별칭이 있으면 두 입력을 정규 주소로 바꾼 사본을 쓴다(Docs/Design/Prefab/
// 23-Pf7eUnpack.ko.md 16.32.6절 — slots 열쇠가 주소 Entity라 선언 subobject의 옛 주소와 정규 주소가
// 이어지지 않는다). 별칭이 없으면 입력을 그대로 가리킨다.
struct MergeCanonicalInputs {
    explicit MergeCanonicalInputs(Allocator& allocator) noexcept
        : firstCopy(allocator), secondCopy(allocator) {
    }

    PrefabOverrideSet firstCopy;
    PrefabOverrideSet secondCopy;
    const PrefabOverrideSet* first = nullptr;
    const PrefabOverrideSet* second = nullptr;
};

Result<void> CanonicalizeMergeInputs(const PrefabArchetype& layer, const PrefabOverrideSet& first,
                                     const PrefabOverrideSet& second,
                                     MergeCanonicalInputs& out) noexcept {
    out.first = &first;
    out.second = &second;
    if (!layer.HasAddressAliases()) {
        return Result<void>::Success();
    }

    if (auto made = CanonicalizePrefabOverrideSet(layer, first, out.firstCopy); !made) {
        return made;
    }

    if (auto made = CanonicalizePrefabOverrideSet(layer, second, out.secondCopy); !made) {
        return made;
    }

    out.first = &out.firstCopy;
    out.second = &out.secondCopy;
    return Result<void>::Success();
}

} // namespace

Result<void> MergePrefabOverrideSets(Allocator& allocator, TypeRegistry& types,
                                     const PrefabArchetype& layer, const PrefabOverrideSet& base,
                                     const PrefabOverrideSet& apply, PrefabOverrideSet& out,
                                     Array<PrefabOverrideIssue>* issues) noexcept {
    // 입력을 결과로 쓰면 읽기 전에 비워진다 — 계약 위반이다.
    if (&out == &base || &out == &apply) {
        Log::Error(LogPrefabMerge, "Prefab merge: the output set aliases an input set");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ClearMergedSet(out);
    MergeCanonicalInputs canonical(allocator);
    if (auto made = CanonicalizeMergeInputs(layer, base, apply, canonical); !made) {
        Log::Error(LogPrefabMerge, "Prefab merge could not canonicalize aliased addresses: {Error}",
                   ErrorCodeName(made.Error()));
        return made;
    }

    Merger merger(allocator, types, layer, *canonical.first, *canonical.second, out, issues, false);
    auto merged = merger.Run();
    if (!merged) {
        Log::Error(LogPrefabMerge, "Prefab merge failed: {Error}", ErrorCodeName(merged.Error()));
        ClearMergedSet(out);
    }

    return merged;
}

Result<void> SubtractPrefabOverrideSet(Allocator& allocator, TypeRegistry& types,
                                       const PrefabArchetype& layer, const PrefabOverrideSet& base,
                                       const PrefabOverrideSet& erase, PrefabOverrideSet& out,
                                       Array<PrefabOverrideIssue>* issues) noexcept {
    if (&out == &base || &out == &erase) {
        Log::Error(LogPrefabMerge, "Prefab subtract: the output set aliases an input set");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ClearMergedSet(out);
    MergeCanonicalInputs canonical(allocator);
    if (auto made = CanonicalizeMergeInputs(layer, base, erase, canonical); !made) {
        Log::Error(LogPrefabMerge,
                   "Prefab subtract could not canonicalize aliased addresses: {Error}",
                   ErrorCodeName(made.Error()));
        return made;
    }

    Merger merger(allocator, types, layer, *canonical.first, *canonical.second, out, issues, true);
    auto subtracted = merger.Run();
    if (!subtracted) {
        Log::Error(LogPrefabMerge, "Prefab subtract failed: {Error}",
                   ErrorCodeName(subtracted.Error()));
        ClearMergedSet(out);
    }

    return subtracted;
}

} // namespace rocks
