#include <PrefabEditor/PrefabApplyLayers.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <ObjectSerialization/ObjectRecord.h>

#include "PrefabOverrideOrder.h"
#include "PrefabOverrideRenumber.h"

// Apply 층 나누기·주소 옮기기다(Docs/Design/Prefab/18-Pf7c1Plan.ko.md 16.29.11절).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabApplyLayers{"Prefab"};

// 어느 층에도 없는 주소의 층 위치 표지다.
constexpr usize SplitNoLayer = NumericLimits<usize>::Max();
// 원형에 없는 원형 칸(고아)의 노드 번호 표지다.
constexpr uint32 SplitNoNode = NumericLimits<uint32>::Max();

void ClearSplitLayers(PrefabApplyLayers& out) noexcept {
    out.variant = false;
    out.layers.Clear();
    out.crossFixes.Clear();
}

bool SplitStepLess(const LevelExpandedReferenceStep& left,
                   const LevelExpandedReferenceStep& right) noexcept {
    if (!(left.field == right.field)) {
        return GuidLess(left.field, right.field);
    }

    if (left.indexed != right.indexed) {
        return !left.indexed;
    }

    return left.index < right.index;
}

bool CrossFixLess(const PrefabApplyCrossFix& left, const PrefabApplyCrossFix& right) noexcept {
    if (left.referrer != right.referrer) {
        return left.referrer < right.referrer;
    }

    const usize count = left.path.Size() < right.path.Size() ? left.path.Size() : right.path.Size();
    for (usize index = 0; index < count; ++index) {
        if (SplitStepLess(left.path[index], right.path[index])) {
            return true;
        }

        if (SplitStepLess(right.path[index], left.path[index])) {
            return false;
        }
    }

    return left.path.Size() < right.path.Size();
}

// 나누기 한 번의 상태다.
class ApplySplitter {
public:
    ApplySplitter(TypeRegistry& types, const PrefabArchetype& archetype,
                  const PrefabApplyPlan& plan, Span<const PrefabOverrideEntryRef> closed,
                  PrefabApplyLayers& out, Array<PrefabOverrideIssue>* issues) noexcept
        : allocator_(out.layers.GetAllocator()), types_(types), archetype_(archetype), plan_(plan),
          set_(plan.set), closed_(closed), out_(out), issues_(issues), pickValues_(allocator_),
          pickKeys_(allocator_), pickAdded_(allocator_), pickRemoved_(allocator_),
          promoted_(allocator_), layerOf_(allocator_), numbers_(allocator_), nodeOf_(allocator_),
          used_(allocator_), addedTypes_(allocator_), nodeTypes_(allocator_), map_(allocator_),
          usedTypes_(allocator_) {
    }

    Result<void> Run() noexcept;

private:
    // 계약 위반 실패다(Error 로그는 호출자 — 원인 항목이 있으면 진단 하나).
    Result<void> Fail(ErrorCode error, AssetDiagnosticCode code, PrefabOverrideEntryRef ref,
                      bool hasEntry) noexcept;
    Result<void> CheckInput() noexcept;
    Result<void> ReadTypes() noexcept;
    Result<void> BuildLayers() noexcept;
    // 층마다 원형 칸은 그 층 고른 항목이 쓰는 칸만 둔다(16.29.11절 — 고아 칸·안 쓰는 칸 없음).
    Result<void> MarkUsed() noexcept;
    Result<void> BuildNumbers() noexcept;
    Result<void> EmitLayer(usize layer) noexcept;
    Result<void> EmitValues(usize layer) noexcept;
    Result<void> EmitKeys(usize layer) noexcept;
    Result<void> EmitAdded(usize layer) noexcept;
    Result<void> EmitRemoved(usize layer) noexcept;
    Result<void> EmitVersions(usize layer) noexcept;
    Result<void> NoteType(const TypeLease* lease) noexcept;

    // 항목 하나의 참조 자리를 본다(층 밖 대상 판정·교차 고침 — 16.29.11절 참조 번호 표).
    Result<void> CheckSlots(PrefabOverrideEntryRef ref, usize layer, uint32 referrer,
                            const TypeLease* lease, Span<const Guid> unitPath, uint32 wireType,
                            Span<const uint8> payload, bool record) noexcept;
    static Result<void> OnSlot(const ReferenceSlotInfo& slot, void* user) noexcept;
    static Result<void> OnMarkSlot(const ReferenceSlotInfo& slot, void* user) noexcept;
    // 항목 값·record의 참조 자리를 visit으로 걷는다(타입을 모르는 값은 걷지 않는다).
    Result<void> VisitSlots(const TypeLease* lease, Span<const Guid> unitPath, uint32 wireType,
                            Span<const uint8> payload, bool record,
                            ReferenceSlotVisit visit) noexcept;
    // S 주소 address를 머리 head 층이 쓴다고 표시한다(다른 층 원형 칸·추가 칸은 표시하지 않는다).
    void MarkUsedSlot(uint32 address, const Guid& head) noexcept;

    Guid HeadOf(uint32 address) const noexcept {
        return plan_.variant ? Guid{} : plan_.layers[address - 1];
    }

    // S 주소의 노드 타입이다(모르면 null — 고아 칸·NestedInstance).
    const TypeLease* TypeOf(uint32 address) const noexcept;
    // 비variant에서 head가 S NestedInstance 추가 항목 NodeGuid면 그 위치다(없으면 added 수).
    usize NestedOfHead(const Guid& head) const noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    const PrefabArchetype& archetype_;
    const PrefabApplyPlan& plan_;
    const PrefabOverrideSet& set_;
    Span<const PrefabOverrideEntryRef> closed_;
    PrefabApplyLayers& out_;
    Array<PrefabOverrideIssue>* issues_;

    Array<uint8> pickValues_;
    Array<uint8> pickKeys_;
    Array<uint8> pickAdded_;
    Array<uint8> pickRemoved_;
    // 새 중첩 배치가 되는 NestedInstance 추가 항목이다(비variant).
    Array<uint8> promoted_;
    // S 주소마다 out 층 위치(없으면 SplitNoLayer)와 그 층 번호다.
    Array<usize> layerOf_;
    Array<uint32> numbers_;
    // S 원형 칸마다 A 노드 번호다(없으면 SplitNoNode).
    Array<uint32> nodeOf_;
    // S 원형 칸마다 같은 층의 고른 항목이 쓰는지다.
    Array<uint8> used_;
    Array<TypeLease> addedTypes_;
    prefab_editor_detail::PrefabNodeTypeTable nodeTypes_;
    // 지금 층의 S 번호 → 층 번호 표다(다른 층·고르지 않은 노드는 0).
    Array<uint32> map_;
    // 지금 층 항목의 노드 타입이다.
    Array<Guid> usedTypes_;

    // 자리 콜백 문맥이다.
    PrefabOverrideEntryRef slotRef_{};
    usize slotLayer_ = 0;
    uint32 slotReferrer_ = 0;
    Guid markHead_{};
};

Result<void> ApplySplitter::Fail(ErrorCode error, AssetDiagnosticCode code,
                                 PrefabOverrideEntryRef ref, bool hasEntry) noexcept {
    if (issues_ != nullptr && hasEntry) {
        PrefabOverrideIssue issue;
        issue.code = code;
        issue.kind = ref.kind;
        issue.entry = ref.entry;
        uint32 address = 0;
        switch (ref.kind) {
        case PrefabOverrideEntryKind::Value:
            address = set_.values[ref.entry].address;
            break;
        case PrefabOverrideEntryKind::Key:
            address = set_.keys[ref.entry].address;
            break;
        case PrefabOverrideEntryKind::Added:
            address = static_cast<uint32>(set_.archetypeNodes + ref.entry + 1);
            break;
        case PrefabOverrideEntryKind::Removed:
            address = set_.removed[ref.entry];
            break;
        case PrefabOverrideEntryKind::CrossReference:
            break;
        }

        if (address != 0 && address <= set_.addresses.Size()) {
            issue.node = set_.addresses[address - 1].node;
            issue.path = plan_.paths[address - 1];
        }

        if (auto pushed = issues_->TryPushBack(issue); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Failure(error);
}

const TypeLease* ApplySplitter::TypeOf(uint32 address) const noexcept {
    if (address == 0 || address > set_.addresses.Size()) {
        return nullptr;
    }

    if (address <= set_.archetypeNodes) {
        const uint32 node = nodeOf_[address - 1];
        return node != SplitNoNode ? &nodeTypes_.Type(node) : nullptr;
    }

    const TypeLease& lease = addedTypes_[address - set_.archetypeNodes - 1];
    return lease.IsValid() ? &lease : nullptr;
}

usize ApplySplitter::NestedOfHead(const Guid& head) const noexcept {
    if (plan_.variant || head == Guid{}) {
        return set_.added.Size();
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        if (set_.added[index].kind == PrefabAddedNodeKind::NestedInstance &&
            set_.addresses[set_.archetypeNodes + index].node == head) {
            return index;
        }
    }

    return set_.added.Size();
}

Result<void> ApplySplitter::CheckInput() noexcept {
    // 목표 기준 plan은 목표 원형과 대조한다(16.29.13절 — 주소 체계가 그 원형이다).
    if (plan_.target != 0 && plan_.target >= plan_.targets.Size()) {
        Log::Error(LogPrefabApplyLayers,
                   "Prefab apply split got plan target {Target} outside its targets", plan_.target);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const AssetId asset = plan_.target != 0 ? plan_.targets[plan_.target].asset : plan_.asset;
    const ContentHash revision =
        plan_.target != 0 ? plan_.targets[plan_.target].revision : plan_.resolvedRevision;
    if (!(archetype_.Asset() == asset) || !(archetype_.ResolvedRevision() == revision)) {
        Log::Error(LogPrefabApplyLayers,
                   "Prefab apply split got archetype {Asset} that did not make the plan of {Plan}",
                   archetype_.Asset().value, asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (plan_.values.Size() != set_.values.Size() || plan_.keys.Size() != set_.keys.Size() ||
        plan_.added.Size() != set_.added.Size() || plan_.removed.Size() != set_.removed.Size() ||
        plan_.layers.Size() != set_.addresses.Size() ||
        plan_.paths.Size() != set_.addresses.Size()) {
        Log::Error(LogPrefabApplyLayers,
                   "Prefab apply split got a plan whose tables do not match its set");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!pickValues_.TryResize(set_.values.Size()) || !pickKeys_.TryResize(set_.keys.Size()) ||
        !pickAdded_.TryResize(set_.added.Size()) || !pickRemoved_.TryResize(set_.removed.Size()) ||
        !promoted_.TryResize(set_.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < closed_.Size(); ++index) {
        const PrefabOverrideEntryRef ref = closed_[index];
        if (index != 0 && !(closed_[index - 1] < ref)) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split needs a closed selection in (kind, entry) order without "
                       "repeats");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Array<uint8>* picks = nullptr;
        PrefabApplyClass klass = PrefabApplyClass::Applicable;
        switch (ref.kind) {
        case PrefabOverrideEntryKind::Value:
            picks = &pickValues_;
            klass = ref.entry < plan_.values.Size() ? plan_.values[ref.entry] : klass;
            break;
        case PrefabOverrideEntryKind::Key:
            picks = &pickKeys_;
            klass = ref.entry < plan_.keys.Size() ? plan_.keys[ref.entry] : klass;
            break;
        case PrefabOverrideEntryKind::Added:
            picks = &pickAdded_;
            klass = ref.entry < plan_.added.Size() ? plan_.added[ref.entry] : klass;
            break;
        case PrefabOverrideEntryKind::Removed:
            picks = &pickRemoved_;
            klass = ref.entry < plan_.removed.Size() ? plan_.removed[ref.entry] : klass;
            break;
        case PrefabOverrideEntryKind::CrossReference:
            break;
        }

        if (picks == nullptr || ref.entry >= picks->Size()) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split entry {Entry} of kind {Kind} is not an override set "
                       "entry",
                       ref.entry, static_cast<uint32>(ref.kind));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (klass != PrefabApplyClass::Applicable) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split entry {Entry} of kind {Kind} cannot be applied (class "
                       "{Class}); close the selection first",
                       ref.entry, static_cast<uint32>(ref.kind), static_cast<uint32>(klass));
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabApplySkipped, ref,
                        true);
        }

        (*picks)[ref.entry] = 1;
    }

    // 고른 값·key가 추가 노드 주소면 그 추가 항목도 골라져 있어야 한다(닫힘이 끈다).
    const auto addedPicked = [&](uint32 address) noexcept {
        if (address <= set_.archetypeNodes || address > set_.addresses.Size()) {
            return true;
        }

        const usize added = address - set_.archetypeNodes - 1;
        return pickAdded_[added] != 0 &&
               !(!plan_.variant && set_.added[added].kind == PrefabAddedNodeKind::NestedInstance);
    };
    for (usize index = 0; index < set_.values.Size(); ++index) {
        if (pickValues_[index] != 0 && !addedPicked(set_.values[index].address)) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split picks an override of added node {Node} without the "
                       "added node",
                       set_.addresses[set_.values[index].address - 1].node);
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabApplySkipped,
                        {PrefabOverrideEntryKind::Value, static_cast<uint32>(index)}, true);
        }
    }

    for (usize index = 0; index < set_.keys.Size(); ++index) {
        if (pickKeys_[index] != 0 && !addedPicked(set_.keys[index].address)) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split picks a key override of added node {Node} without the "
                       "added node",
                       set_.addresses[set_.keys[index].address - 1].node);
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabApplySkipped,
                        {PrefabOverrideEntryKind::Key, static_cast<uint32>(index)}, true);
        }
    }

    // 고른 추가 항목의 추가 부모도 골라져 있어야 한다(닫힘이 조상을 끈다).
    for (usize index = 0; index < set_.added.Size(); ++index) {
        const PrefabAddedNode& node = set_.added[index];
        promoted_[index] = !plan_.variant && pickAdded_[index] != 0 &&
                                   node.kind == PrefabAddedNodeKind::NestedInstance
                               ? 1
                               : 0;
        const uint32 parent = node.parent;
        if (pickAdded_[index] != 0 && parent > set_.archetypeNodes &&
            pickAdded_[parent - set_.archetypeNodes - 1] == 0) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split picks added node {Node} without its added parent",
                       set_.addresses[set_.archetypeNodes + index].node);
            return Fail(
                ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabApplySkipped,
                PrefabOverrideEntryRef{PrefabOverrideEntryKind::Added, static_cast<uint32>(index)},
                true);
        }
    }

    return Result<void>::Success();
}

Result<void> ApplySplitter::ReadTypes() noexcept {
    if (auto read = nodeTypes_.Read(types_, archetype_); !read) {
        Log::Error(LogPrefabApplyLayers, "Prefab apply split: archetype node types are not usable");
        return read;
    }

    if (!nodeOf_.TryResize(set_.archetypeNodes) || !addedTypes_.TryResize(set_.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32 index = 0; index < set_.archetypeNodes; ++index) {
        auto found = archetype_.FindNode(set_.addresses[index]);
        if (!found && found.Error() != ErrorCode::NotFound) {
            return Result<void>::Failure(found.Error());
        }

        nodeOf_[index] = found ? found.Value() : SplitNoNode;
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        const PrefabAddedNode& node = set_.added[index];
        auto lease = prefab_editor_detail::AcquirePrefabAddedNodeType(
            types_, node, node.parent != 0 ? TypeOf(node.parent) : nullptr);
        if (!lease) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split: added node {Node} type is not usable: {Error}",
                       set_.addresses[set_.archetypeNodes + index].node,
                       ErrorCodeName(lease.Error()));
            return Result<void>::Failure(lease.Error());
        }

        addedTypes_[index] = Move(lease.Value());
    }

    return Result<void>::Success();
}

Result<void> ApplySplitter::BuildLayers() noexcept {
    Array<Guid> heads(allocator_);
    const auto note = [&](const Guid& head) noexcept -> Result<void> {
        if (head == Guid{}) {
            return Result<void>::Success();
        }

        for (const Guid& seen : heads) {
            if (seen == head) {
                return Result<void>::Success();
            }
        }

        return heads.TryPushBack(head);
    };
    // 층 머리가 S NestedInstance인데 그 항목을 고르지 않았으면 계약 위반이다(닫힘이 끈다).
    const auto checkNested = [&](const Guid& head, PrefabOverrideEntryRef ref) noexcept {
        const usize nested = NestedOfHead(head);
        if (nested < set_.added.Size() && pickAdded_[nested] == 0) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split picks an entry inside added nested instance {Node} "
                       "without the nested instance",
                       head);
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabApplySkipped, ref,
                        true);
        }

        return note(head);
    };

    for (usize index = 0; index < set_.values.Size(); ++index) {
        if (pickValues_[index] != 0) {
            if (auto ok = checkNested(HeadOf(set_.values[index].address),
                                      {PrefabOverrideEntryKind::Value, static_cast<uint32>(index)});
                !ok) {
                return ok;
            }
        }
    }

    for (usize index = 0; index < set_.keys.Size(); ++index) {
        if (pickKeys_[index] != 0) {
            if (auto ok = checkNested(HeadOf(set_.keys[index].address),
                                      {PrefabOverrideEntryKind::Key, static_cast<uint32>(index)});
                !ok) {
                return ok;
            }
        }
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        if (pickAdded_[index] == 0) {
            continue;
        }

        const PrefabOverrideEntryRef ref{PrefabOverrideEntryKind::Added,
                                         static_cast<uint32>(index)};
        const Guid head = promoted_[index] != 0
                              ? set_.addresses[set_.archetypeNodes + index].node
                              : HeadOf(static_cast<uint32>(set_.archetypeNodes + index + 1));
        if (auto ok = promoted_[index] != 0 ? note(head) : checkNested(head, ref); !ok) {
            return ok;
        }
    }

    for (usize index = 0; index < set_.removed.Size(); ++index) {
        if (pickRemoved_[index] != 0) {
            if (auto ok =
                    checkNested(HeadOf(set_.removed[index]),
                                {PrefabOverrideEntryKind::Removed, static_cast<uint32>(index)});
                !ok) {
                return ok;
            }
        }
    }

    heads.Sort([](const Guid& left, const Guid& right) noexcept { return GuidLess(left, right); });
    Allocator& setAllocator = out_.layers.GetAllocator();
    if (auto pushed = out_.layers.TryPushBack(PrefabApplyLayer(setAllocator)); !pushed) {
        return pushed;
    }

    for (const Guid& head : heads) {
        PrefabApplyLayer layer(setAllocator);
        layer.head = head;
        for (usize index = 0; index < set_.added.Size(); ++index) {
            if (promoted_[index] != 0 && set_.addresses[set_.archetypeNodes + index].node == head) {
                layer.nestedAdded = static_cast<uint32>(index + 1);
                layer.prefab = set_.added[index].prefab.asset;
                layer.transform = set_.added[index].transform;
            }
        }

        if (auto pushed = out_.layers.TryPushBack(Move(layer)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ApplySplitter::BuildNumbers() noexcept {
    const usize count = set_.addresses.Size();
    if (!layerOf_.TryResize(count) || !numbers_.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const auto layerOfHead = [&](const Guid& head) noexcept -> usize {
        for (usize layer = 0; layer < out_.layers.Size(); ++layer) {
            if (out_.layers[layer].head == head) {
                return layer;
            }
        }

        return SplitNoLayer;
    };

    // 원형 칸(그 층이 쓰는 것만)이 모두 추가 칸 앞이라 S 순서 한 번에 층마다 원형 칸·추가 칸 번호가
    // 정해진다.
    for (usize index = 0; index < count; ++index) {
        layerOf_[index] = SplitNoLayer;
        numbers_[index] = 0;
        const bool archetypeSlot = index < set_.archetypeNodes;
        if (archetypeSlot && used_[index] == 0) {
            continue;
        }

        if (!archetypeSlot && (pickAdded_[index - set_.archetypeNodes] == 0 ||
                               promoted_[index - set_.archetypeNodes] != 0)) {
            continue;
        }

        const Guid head = HeadOf(static_cast<uint32>(index + 1));
        const usize layer = layerOfHead(head);
        if (layer == SplitNoLayer) {
            continue;
        }

        PrefabOverrideSet& target = out_.layers[layer].set;
        const PrefabNodeAddress& source = set_.addresses[index];
        PrefabNodeAddress address(target.addresses.GetAllocator());
        address.node = source.node;
        // 중첩 층 원형 칸은 경로 머리를 벗긴다(16.28.4절).
        const Span<const Guid> path = source.instancePath.View();
        const usize skip = archetypeSlot && head != Guid{} ? 1 : 0;
        if (!address.instancePath.TryAppend(
                Span<const Guid>(path.Data() + skip, path.Size() - skip)) ||
            !target.addresses.TryPushBack(Move(address))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (archetypeSlot) {
            target.archetypeNodes = static_cast<uint32>(target.addresses.Size());
        }

        layerOf_[index] = layer;
        numbers_[index] = static_cast<uint32>(target.addresses.Size());
    }

    return Result<void>::Success();
}

Result<void> ApplySplitter::OnSlot(const ReferenceSlotInfo& slot, void* user) noexcept {
    auto& self = *static_cast<ApplySplitter*>(user);
    const PrefabOverrideSet& set = self.set_;
    const uint32 target = slot.number;
    if (target == 0 || target > set.addresses.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    // 고르지 않은 추가 노드·새 중첩 배치(객체가 아님)를 가리키면 계약 위반이다.
    if (target > set.archetypeNodes) {
        const usize added = target - set.archetypeNodes - 1;
        if (self.pickAdded_[added] == 0 || self.promoted_[added] != 0) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split: an entry refers to added node {Node} outside the "
                       "selection",
                       set.addresses[target - 1].node);
            return self.Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabApplySkipped,
                             self.slotRef_, true);
        }
    }

    const Guid head = self.HeadOf(target);
    const Guid layerHead = self.out_.layers[self.slotLayer_].head;
    if (head == layerHead) {
        return Result<void>::Success();
    }

    // 다른 층 대상: 본문 층 항목이고 다시 찾을 수 있는 자리면 교차 고침이다.
    if (layerHead != Guid{} || !slot.addressable) {
        Log::Error(LogPrefabApplyLayers,
                   "Prefab apply split: an entry of layer {Layer} refers to node {Node} of another "
                   "layer; the plan classifies it CrossLayer",
                   layerHead, set.addresses[target - 1].node);
        return self.Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabApplySkipped,
                         self.slotRef_, true);
    }

    Allocator& allocator = self.out_.crossFixes.GetAllocator();
    PrefabApplyCrossFix fix(allocator);
    fix.referrer = self.slotReferrer_;
    fix.weak = slot.weak;
    for (const PathStep& step : slot.path) {
        LevelExpandedReferenceStep copy;
        copy.field = step.fieldId;
        copy.indexed = step.selector == PathSelector::Index;
        copy.index = copy.indexed ? step.index : 0;
        if (auto pushed = fix.path.TryPushBack(copy); !pushed) {
            return pushed;
        }
    }

    const PrefabNodeAddress& address = set.addresses[target - 1];
    fix.target.node = address.node;
    // 원형 노드는 A 주소 그대로, 추가 노드는 그 층 머리 아래 빈 경로 주소다.
    const bool ok =
        target <= set.archetypeNodes
            ? static_cast<bool>(fix.target.instancePath.TryAppend(address.instancePath.View()))
            : fix.target.instancePath.TryPushBack(head).IsOk();
    if (!ok) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return self.out_.crossFixes.TryPushBack(Move(fix));
}

Result<void> ApplySplitter::CheckSlots(PrefabOverrideEntryRef ref, usize layer, uint32 referrer,
                                       const TypeLease* lease, Span<const Guid> unitPath,
                                       uint32 wireType, Span<const uint8> payload,
                                       bool record) noexcept {
    slotRef_ = ref;
    slotLayer_ = layer;
    slotReferrer_ = referrer;
    return VisitSlots(lease, unitPath, wireType, payload, record, &OnSlot);
}

Result<void> ApplySplitter::VisitSlots(const TypeLease* lease, Span<const Guid> unitPath,
                                       uint32 wireType, Span<const uint8> payload, bool record,
                                       ReferenceSlotVisit visit) noexcept {
    if (record) {
        if (payload.IsEmpty()) {
            return Result<void>::Success();
        }

        auto visited = VisitRecordReferenceSlots(allocator_, types_, payload, visit, this);
        return visited ? Result<void>::Success() : Result<void>::Failure(visited.Error());
    }

    // 타입을 모르면 걸을 수 없다 — 번호 다시 쓰기가 wire로 훑어 바뀔 번호가 있으면 NeedsReview로
    // 거부한다(층 밖 참조도 이 길로 실패한다).
    if (lease == nullptr) {
        return Result<void>::Success();
    }

    auto visited =
        VisitUnitReferenceSlots(allocator_, types_, *lease, unitPath, ReferenceUnitSlot::Whole,
                                wireType, payload, visit, this);
    return visited ? Result<void>::Success() : Result<void>::Failure(visited.Error());
}

void ApplySplitter::MarkUsedSlot(uint32 address, const Guid& head) noexcept {
    if (address != 0 && address <= set_.archetypeNodes && HeadOf(address) == head) {
        used_[address - 1] = 1;
    }
}

Result<void> ApplySplitter::OnMarkSlot(const ReferenceSlotInfo& slot, void* user) noexcept {
    auto& self = *static_cast<ApplySplitter*>(user);
    if (slot.number == 0 || slot.number > self.set_.addresses.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    self.MarkUsedSlot(slot.number, self.markHead_);
    return Result<void>::Success();
}

Result<void> ApplySplitter::MarkUsed() noexcept {
    if (!used_.TryResize(set_.archetypeNodes)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint8& mark : used_) {
        mark = 0;
    }

    for (usize index = 0; index < set_.values.Size(); ++index) {
        const PrefabValueOverride& value = set_.values[index];
        if (pickValues_[index] == 0) {
            continue;
        }

        markHead_ = HeadOf(value.address);
        MarkUsedSlot(value.address, markHead_);
        if (auto visited = VisitSlots(TypeOf(value.address), value.path.View(), value.wireType,
                                      value.payload.View(), false, &OnMarkSlot);
            !visited) {
            return visited;
        }
    }

    for (usize index = 0; index < set_.keys.Size(); ++index) {
        if (pickKeys_[index] != 0) {
            MarkUsedSlot(set_.keys[index].address, HeadOf(set_.keys[index].address));
        }
    }

    for (usize index = 0; index < set_.removed.Size(); ++index) {
        if (pickRemoved_[index] != 0) {
            MarkUsedSlot(set_.removed[index], HeadOf(set_.removed[index]));
        }
    }

    for (usize index = 0; index < set_.added.Size(); ++index) {
        const PrefabAddedNode& node = set_.added[index];
        if (pickAdded_[index] == 0 || promoted_[index] != 0) {
            continue;
        }

        markHead_ = HeadOf(static_cast<uint32>(set_.archetypeNodes + index + 1));
        MarkUsedSlot(node.parent, markHead_);
        if (auto visited = VisitSlots(nullptr, {}, 0, node.record.View(), true, &OnMarkSlot);
            !visited) {
            return visited;
        }
    }

    // 고른 항목은 Applicable이라 고아 칸을 쓰지 않는다 — 쓰면 plan과 집합이 어긋났다.
    for (uint32 index = 0; index < set_.archetypeNodes; ++index) {
        if (used_[index] != 0 && nodeOf_[index] == SplitNoNode) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split: a picked entry uses address {Node} that the archetype "
                       "does not have",
                       set_.addresses[index].node);
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabApplySkipped, {},
                        false);
        }
    }

    return Result<void>::Success();
}

Result<void> ApplySplitter::NoteType(const TypeLease* lease) noexcept {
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

Result<void> ApplySplitter::EmitValues(usize layer) noexcept {
    PrefabOverrideSet& target = out_.layers[layer].set;
    Allocator& setAllocator = target.values.GetAllocator();
    for (usize index = 0; index < set_.values.Size(); ++index) {
        const PrefabValueOverride& value = set_.values[index];
        if (pickValues_[index] == 0 || layerOf_[value.address - 1] != layer) {
            continue;
        }

        const PrefabOverrideEntryRef ref{PrefabOverrideEntryKind::Value,
                                         static_cast<uint32>(index)};
        const TypeLease* lease = TypeOf(value.address);
        if (auto checked =
                CheckSlots(ref, layer, numbers_[value.address - 1], lease, value.path.View(),
                           value.wireType, value.payload.View(), false);
            !checked) {
            return checked;
        }

        PrefabValueOverride copy(setAllocator);
        copy.address = numbers_[value.address - 1];
        copy.wireType = value.wireType;
        if (!copy.path.TryAppend(value.path.View()) ||
            !copy.payload.TryAppend(value.payload.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto safe = prefab_editor_detail::RenumberPrefabValueReferences(
            allocator_, types_, copy, lease, set_.typeVersions.View(), map_.View());
        if (!safe) {
            return Result<void>::Failure(safe.Error());
        }

        if (!safe.Value()) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split: references in an override of node {Node} cannot be "
                       "renumbered safely; re-save the prefab first",
                       set_.addresses[value.address - 1].node);
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverrideNeedsReview,
                        ref, true);
        }

        if (auto noted = NoteType(lease); !noted) {
            return noted;
        }

        if (auto pushed = target.values.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ApplySplitter::EmitKeys(usize layer) noexcept {
    PrefabOverrideSet& target = out_.layers[layer].set;
    Allocator& setAllocator = target.keys.GetAllocator();
    for (usize index = 0; index < set_.keys.Size(); ++index) {
        const PrefabKeyOverride& key = set_.keys[index];
        if (pickKeys_[index] == 0 || layerOf_[key.address - 1] != layer) {
            continue;
        }

        // key 값은 참조가 될 수 없다(IsPrefabKeyedMapValueKind) — 번호를 다시 쓰지 않는다.
        PrefabKeyOverride copy(setAllocator);
        copy.address = numbers_[key.address - 1];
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

        if (auto pushed = target.keys.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ApplySplitter::EmitAdded(usize layer) noexcept {
    PrefabOverrideSet& target = out_.layers[layer].set;
    Allocator& setAllocator = target.added.GetAllocator();
    for (usize index = 0; index < set_.added.Size(); ++index) {
        const uint32 address = static_cast<uint32>(set_.archetypeNodes + index + 1);
        if (layerOf_[address - 1] != layer) {
            continue;
        }

        const PrefabAddedNode& node = set_.added[index];
        const PrefabOverrideEntryRef ref{PrefabOverrideEntryKind::Added,
                                         static_cast<uint32>(index)};
        // 부모는 같은 층이다(층은 부모를 따른다) — 다르면 plan이 어긋났다.
        uint32 parent = 0;
        if (node.parent != 0) {
            if (layerOf_[node.parent - 1] != layer) {
                Log::Error(LogPrefabApplyLayers,
                           "Prefab apply split: added node {Node} and its parent are in different "
                           "layers",
                           set_.addresses[address - 1].node);
                return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabApplySkipped,
                            ref, true);
            }

            parent = numbers_[node.parent - 1];
        }

        if (auto checked = CheckSlots(ref, layer, numbers_[address - 1], nullptr, {}, 0,
                                      node.record.View(), true);
            !checked) {
            return checked;
        }

        PrefabAddedNode copy(setAllocator);
        copy.kind = node.kind;
        copy.parent = parent;
        copy.subobject = node.subobject;
        copy.type = node.type;
        copy.name = node.name;
        copy.schemaVersion = node.schemaVersion;
        copy.transform = node.transform;
        if (!copy.record.TryAppend(node.record.View()) || !copy.prefab.TryAssign(node.prefab)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto safe = prefab_editor_detail::RenumberPrefabRecordReferences(
            allocator_, types_, copy.record, node.record.View(), map_.View());
        if (!safe) {
            return Result<void>::Failure(safe.Error());
        }

        if (!safe.Value()) {
            Log::Error(LogPrefabApplyLayers,
                       "Prefab apply split: references in added node {Node} cannot be renumbered "
                       "safely; re-save the prefab first",
                       set_.addresses[address - 1].node);
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabOverrideNeedsReview,
                        ref, true);
        }

        if (auto noted = NoteType(TypeOf(address)); !noted) {
            return noted;
        }

        if (auto pushed = target.added.TryPushBack(Move(copy)); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ApplySplitter::EmitRemoved(usize layer) noexcept {
    PrefabOverrideSet& target = out_.layers[layer].set;
    for (usize index = 0; index < set_.removed.Size(); ++index) {
        const uint32 address = set_.removed[index];
        if (pickRemoved_[index] == 0 || layerOf_[address - 1] != layer) {
            continue;
        }

        if (auto pushed = target.removed.TryPushBack(numbers_[address - 1]); !pushed) {
            return pushed;
        }
    }

    // 원형 칸 번호는 S 순서를 따르므로 이미 오름차순이다.
    return Result<void>::Success();
}

Result<void> ApplySplitter::EmitVersions(usize layer) noexcept {
    // 수집은 typeVersions에 값·key를 둔 노드의 타입 행만 쓴다(AddTypeVersion) — 그래서 층 항목의
    // 노드 타입 행만 남기면 된다(struct 타입 행이 생기면 여기서 함께 걸러야 한다).
    PrefabOverrideSet& target = out_.layers[layer].set;
    for (const PrefabTypeVersion& row : set_.typeVersions) {
        for (const Guid& type : usedTypes_) {
            if (type == row.type) {
                if (auto pushed = target.typeVersions.TryPushBack(row); !pushed) {
                    return pushed;
                }

                break;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ApplySplitter::EmitLayer(usize layer) noexcept {
    if (!map_.TryResize(set_.addresses.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < set_.addresses.Size(); ++index) {
        map_[index] = layerOf_[index] == layer ? numbers_[index] : 0;
    }

    usedTypes_.Clear();
    if (auto ok = EmitValues(layer); !ok) {
        return ok;
    }

    if (auto ok = EmitKeys(layer); !ok) {
        return ok;
    }

    if (auto ok = EmitAdded(layer); !ok) {
        return ok;
    }

    if (auto ok = EmitRemoved(layer); !ok) {
        return ok;
    }

    if (auto ok = EmitVersions(layer); !ok) {
        return ok;
    }

    PrefabOverrideSet& target = out_.layers[layer].set;
    target.values.Sort(prefab_editor_detail::ValueOverrideLess);
    target.keys.Sort(prefab_editor_detail::KeyOverrideLess);
    AssetDiagnostic failure;
    if (auto valid =
            ValidatePrefabOverrideSet(allocator_, target, PrefabOverrideSource::Caller, &failure);
        !valid) {
        Log::Error(LogPrefabApplyLayers,
                   "Prefab apply split: the set of layer {Layer} is invalid ({Code})",
                   out_.layers[layer].head, static_cast<uint32>(failure.code));
        return valid;
    }

    return Result<void>::Success();
}

Result<void> ApplySplitter::Run() noexcept {
    out_.variant = plan_.variant;
    if (auto ok = CheckInput(); !ok) {
        return ok;
    }

    if (auto ok = ReadTypes(); !ok) {
        return ok;
    }

    if (auto ok = BuildLayers(); !ok) {
        return ok;
    }

    if (auto ok = MarkUsed(); !ok) {
        return ok;
    }

    if (auto ok = BuildNumbers(); !ok) {
        return ok;
    }

    for (usize layer = 0; layer < out_.layers.Size(); ++layer) {
        if (auto ok = EmitLayer(layer); !ok) {
            return ok;
        }
    }

    out_.crossFixes.Sort(CrossFixLess);
    return Result<void>::Success();
}

} // namespace

Result<void> SplitPrefabApplyLayers(TypeRegistry& types, const PrefabArchetype& archetype,
                                    const PrefabApplyPlan& plan,
                                    Span<const PrefabOverrideEntryRef> closed,
                                    PrefabApplyLayers& out,
                                    Array<PrefabOverrideIssue>* issues) noexcept {
    ClearSplitLayers(out);
    ApplySplitter splitter(types, archetype, plan, closed, out, issues);
    auto ran = splitter.Run();
    if (!ran) {
        ClearSplitLayers(out);
    }

    return ran;
}

} // namespace rocks
