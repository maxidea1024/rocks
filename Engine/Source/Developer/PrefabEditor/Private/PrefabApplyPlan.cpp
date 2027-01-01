#include <PrefabEditor/PrefabApplyPlan.h>

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Meta/EditorMetadata.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabOverrideCollect.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>
#include "PrefabApplyPlanInternal.h"
#include "PrefabNativeEditData.h"

// Apply 준비 분류와 고르기 닫힘이다(Docs/Design/Prefab/18-Pf7c1Plan.ko.md 16.29.10절).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabApplyPlan{"Prefab"};

// 실효 이름(도구 이름, 없으면 C++ 이름)이 name인 생성 스키마 필드의 ID다(없으면 Fatal).
Guid ApplyPlanFieldId(Span<const FieldSchema> fields, StringView name) noexcept {
    for (const FieldSchema& field : fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("Prefab apply plan: reflected field missing from generated schema");
}

const FieldSchema* ApplyPlanFindField(const TypeSchema& schema, const Guid& id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

void ClearApplyPlan(PrefabApplyPlan& plan) noexcept {
    PrefabOverrideSet& set = plan.set;
    set.addresses.Clear();
    set.archetypeNodes = 0;
    set.values.Clear();
    set.keys.Clear();
    set.added.Clear();
    set.removed.Clear();
    set.typeVersions.Clear();
    plan.values.Clear();
    plan.keys.Clear();
    plan.added.Clear();
    plan.removed.Clear();
    plan.carried.Clear();
    plan.layers.Clear();
    plan.paths.Clear();
    plan.links.Clear();
    plan.skippedStates.Clear();
    plan.targets.Clear();
    plan.target = 0;
    plan.valueTargets.Clear();
    plan.keyTargets.Clear();
    plan.addedTargets.Clear();
    plan.removedTargets.Clear();
    plan.valueOrigins.Clear();
    plan.keyOrigins.Clear();
    plan.addedOrigins.Clear();
    plan.removedOrigins.Clear();
    plan.variant = false;
    plan.instanceGuid = Guid{};
    plan.asset = AssetId{};
    plan.resolvedRevision = ContentHash{};
}

// 분류 판정 표지다(항목 하나 — 우선순위는 Pick이 정한다).
struct EntryFlags {
    bool instanceScope = false;
    bool placement = false;
    bool carried = false;
    bool external = false;
    bool crossLayer = false;
};

PrefabApplyClass Pick(const EntryFlags& flags) noexcept {
    if (flags.instanceScope) {
        return PrefabApplyClass::InstanceScope;
    }

    if (flags.placement) {
        return PrefabApplyClass::Placement;
    }

    if (flags.carried) {
        return PrefabApplyClass::Carried;
    }

    if (flags.external) {
        return PrefabApplyClass::External;
    }

    return flags.crossLayer ? PrefabApplyClass::CrossLayer : PrefabApplyClass::Applicable;
}

// 분류기다(PlanPrefabApply 한 번).
class ApplyPlanner {
public:
    ApplyPlanner(Allocator& allocator, World& world, const PrefabArchetype& archetype,
                 PrefabApplyPlan& plan, const HashMap<ObjectHandle, uint32>& numbers,
                 Array<prefab_editor_detail::PrefabApplyReference>* references) noexcept
        : allocator_(allocator), registry_(world.Objects()), access_(world.Access()),
          archetype_(archetype), plan_(plan), set_(plan.set), numbers_(numbers),
          references_(references), handles_(allocator), entities_(allocator), topRoots_(allocator) {
        softEntityField_ = ApplyPlanFieldId(GeneratedType<SoftEntityId>::Schema().fields, "entity");
        relativeTransformField_ =
            ApplyPlanFieldId(GeneratedType<SceneComponent>::Schema().fields, "relativeTransform");
        attachParentField_ =
            ApplyPlanFieldId(GeneratedType<SceneComponent>::Schema().fields, "attachParent");
    }

    Result<void> Run(Span<const uint32> topRoots) noexcept;

private:
    Result<void> BuildTables(Span<const uint32> topRoots) noexcept;
    Result<void> ClassifyValues() noexcept;
    Result<void> ClassifyKeys() noexcept;
    Result<void> ClassifyAdded() noexcept;
    bool IsCarried(PrefabOverrideEntryKind kind, usize entry) const noexcept;
    Result<TypeLease> LeaseOf(uint32 address) noexcept;
    // 참조 자리 걷기 상태를 지금 항목에 맞춘다.
    void BeginEntry(PrefabOverrideEntryRef from, uint32 address) noexcept;
    Result<void> FinishLinks() noexcept;
    Result<void> AddLink(uint32 added) noexcept;
    static Result<void> OnSlot(const ReferenceSlotInfo& slot, void* user) noexcept;
    static Result<Guid> OnSoftEntity(Guid value, void* user) noexcept;
    Result<void> NoteSoftEntity(const Guid& value) noexcept;
    // 걷는 항목이 가리킨 주소를 references_에 붙인다(null이면 하지 않는다).
    Result<void> NoteReference(uint32 address) noexcept;

    Allocator& allocator_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    const PrefabArchetype& archetype_;
    PrefabApplyPlan& plan_;
    PrefabOverrideSet& set_;
    const HashMap<ObjectHandle, uint32>& numbers_;
    Array<prefab_editor_detail::PrefabApplyReference>* references_;
    // 주소 번호 - 1 → 살아 있는 handle이다(원형에 없거나 지운 주소는 null).
    Array<ObjectHandle> handles_;
    // S 주소의 인스턴스 지역 Entity → 주소 번호다(원형 주소는 PrefabArchetype::AddressEntity, 추가
    // 노드는 주소 계산 — 수집이 정규화한 SoftEntityId 값).
    HashMap<Guid, uint32> entities_;
    HashSet<uint32> topRoots_;
    Guid softEntityField_;
    Guid relativeTransformField_;
    Guid attachParentField_;
    // 걷는 항목의 상태다.
    PrefabOverrideEntryRef from_{};
    Guid fromLayer_;
    ObjectHandle owner_;
    EntryFlags flags_{};
    // 걷는 항목이 가리킨 추가 항목이다(항목 끝에 정렬·겹침 제거 뒤 links에 붙인다).
    Array<uint32> pending_{allocator_};
};

Result<void> ApplyPlanner::Run(Span<const uint32> topRoots) noexcept {
    if (auto built = BuildTables(topRoots); !built) {
        return built;
    }

    if (auto values = ClassifyValues(); !values) {
        return values;
    }

    if (auto keys = ClassifyKeys(); !keys) {
        return keys;
    }

    if (auto added = ClassifyAdded(); !added) {
        return added;
    }

    // 삭제 항목은 늘 올릴 수 있다(삭제한 노드의 Outer 자손은 원형에서 함께 사라진다).
    if (!plan_.removed.TryResize(set_.removed.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (PrefabApplyClass& entry : plan_.removed) {
        entry = PrefabApplyClass::Applicable;
    }

    return Result<void>::Success();
}

Result<void> ApplyPlanner::BuildTables(Span<const uint32> topRoots) noexcept {
    const usize count = set_.addresses.Size();
    if (!handles_.TryResize(count) || !plan_.layers.TryResize(count) ||
        !plan_.paths.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Result<void> mapped = Result<void>::Success();
    numbers_.ForEach([&](const ObjectHandle& handle, const uint32& number) noexcept {
        if (number == 0 || number > count) {
            mapped = Result<void>::Failure(ErrorCode::InvalidArgument);
            return;
        }

        handles_[number - 1] = handle;
    });
    if (!mapped) {
        Log::Error(LogPrefabApplyPlan,
                   "Prefab apply plan: collect numbers exceed the address table");
        return mapped;
    }

    for (const uint32 number : topRoots) {
        if (auto added = topRoots_.Add(number); !added) {
            return Result<void>::Failure(added.Error());
        }
    }

    for (usize index = 0; index < count; ++index) {
        const PrefabNodeAddress& address = set_.addresses[index];
        const uint32 number = static_cast<uint32>(index + 1);
        if (index < set_.archetypeNodes) {
            plan_.layers[index] =
                plan_.variant || address.instancePath.IsEmpty() ? Guid{} : address.instancePath[0];
            // 원형에 없는 주소(옮긴 고아)만 NoPath다. 그 밖의 찾기 오류는 실패다.
            auto node = archetype_.FindNode(address);
            if (!node && node.Error() != ErrorCode::NotFound) {
                return Result<void>::Failure(node.Error());
            }

            plan_.paths[index] = node ? archetype_.NodePaths()[node.Value()] : PrefabIssueNoPath;
        } else {
            const uint32 parent = set_.added[index - set_.archetypeNodes].parent;
            // 부모는 늘 앞 주소다(검증이 본다).
            plan_.layers[index] =
                plan_.variant || parent == 0 || parent > index ? Guid{} : plan_.layers[parent - 1];
            plan_.paths[index] = 0;
        }

        // 수집이 정규화한 SoftEntityId 값(인스턴스 지역 Entity)과 대조하는 표다(Docs/Design/
        // Prefab/24-Pf7e3OneLevel.ko.md 16.33.3절): 원형 주소는 원형이 Entity로 계산하고(찾은
        // 노드는 그 NodeEntity, 옮긴 고아는 가장 긴 접두 경로 행의 Entity 경로), 추가 노드는 주소로
        // 계산한 값이다.
        const Guid entity =
            index < set_.archetypeNodes
                ? archetype_.AddressEntity(address.instancePath.View(), address.node)
                : DerivePrefabAddressEntity(address.instancePath.View(), address.node);

        if (auto inserted = entities_.InsertOrAssign(entity, number); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    return Result<void>::Success();
}

bool ApplyPlanner::IsCarried(PrefabOverrideEntryKind kind, usize entry) const noexcept {
    const PrefabOverrideEntryRef wanted{kind, static_cast<uint32>(entry)};
    usize low = 0;
    usize high = plan_.carried.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (plan_.carried[middle] < wanted) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < plan_.carried.Size() && plan_.carried[low] == wanted;
}

Result<TypeLease> ApplyPlanner::LeaseOf(uint32 address) noexcept {
    const ObjectHandle handle =
        address != 0 && address <= handles_.Size() ? handles_[address - 1] : ObjectHandle{};
    if (handle.IsNull()) {
        // 옮기지 않은 항목은 살아 있는 노드에만 있다(수집 규칙) — 어기면 계약 위반이다.
        Log::Error(LogPrefabApplyPlan,
                   "Prefab apply plan: entry address {Address} has no live node in the collect "
                   "numbers",
                   address);
        return Result<TypeLease>::Failure(ErrorCode::InvalidArgument);
    }

    return registry_.AcquireType(access_, handle);
}

void ApplyPlanner::BeginEntry(PrefabOverrideEntryRef from, uint32 address) noexcept {
    from_ = from;
    fromLayer_ = plan_.layers[address - 1];
    owner_ = handles_[address - 1];
    flags_ = EntryFlags{};
    pending_.Clear();
}

Result<void> ApplyPlanner::AddLink(uint32 added) noexcept {
    for (const uint32 seen : pending_) {
        if (seen == added) {
            return Result<void>::Success();
        }
    }

    return pending_.TryPushBack(added);
}

Result<void> ApplyPlanner::FinishLinks() noexcept {
    pending_.Sort();
    for (const uint32 added : pending_) {
        PrefabApplyLink link;
        link.from = from_;
        link.added = added;
        if (auto pushed = plan_.links.TryPushBack(link); !pushed) {
            return pushed;
        }
    }

    return Result<void>::Success();
}

Result<void> ApplyPlanner::NoteReference(uint32 address) noexcept {
    if (references_ == nullptr || address == 0) {
        return Result<void>::Success();
    }

    prefab_editor_detail::PrefabApplyReference reference;
    reference.from = from_;
    reference.address = address;
    return references_->TryPushBack(reference);
}

Result<void> ApplyPlanner::OnSlot(const ReferenceSlotInfo& slot, void* user) noexcept {
    auto& self = *static_cast<ApplyPlanner*>(user);
    const PrefabOverrideSet& set = self.set_;
    if (slot.number > set.addresses.Size()) {
        // 수집 결과의 번호는 늘 주소 표 안이다.
        Log::Error(LogPrefabApplyPlan,
                   "Prefab apply plan: reference number {Number} is outside the address table",
                   slot.number);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto noted = self.NoteReference(slot.number); !noted) {
        return noted;
    }

    if (slot.number > set.archetypeNodes) {
        if (auto linked = self.AddLink(slot.number - set.archetypeNodes - 1); !linked) {
            return linked;
        }
    }

    if (self.plan_.variant) {
        return Result<void>::Success();
    }

    const Guid& target = self.plan_.layers[slot.number - 1];
    if (target == self.fromLayer_) {
        return Result<void>::Success();
    }

    // 중첩 층 항목은 자기 층 밖을 가리킬 수 없다(P6-D9).
    if (!(self.fromLayer_ == Guid{})) {
        self.flags_.crossLayer = true;
        return Result<void>::Success();
    }

    // 본문 층 → 중첩 층: 행으로 담을 수 있는 자리만 올린다(16.29.2절 R4).
    if (!slot.addressable || self.owner_.IsNull()) {
        self.flags_.crossLayer = true;
        return Result<void>::Success();
    }

    auto rowable =
        IsPrefabCrossReferenceSlot(self.registry_, self.access_, self.owner_, slot.path, slot.weak);
    if (!rowable) {
        return Result<void>::Failure(rowable.Error());
    }

    if (!rowable.Value()) {
        self.flags_.crossLayer = true;
    }

    return Result<void>::Success();
}

Result<void> ApplyPlanner::NoteSoftEntity(const Guid& value) noexcept {
    if (value == Guid{}) {
        return Result<void>::Success();
    }

    const uint32* number = entities_.Find(value);
    if (number == nullptr) {
        flags_.external = true;
        return Result<void>::Success();
    }

    if (auto noted = NoteReference(*number); !noted) {
        return noted;
    }

    if (*number > set_.archetypeNodes) {
        return AddLink(*number - set_.archetypeNodes - 1);
    }

    return Result<void>::Success();
}

Result<Guid> ApplyPlanner::OnSoftEntity(Guid value, void* user) noexcept {
    auto& self = *static_cast<ApplyPlanner*>(user);
    if (auto noted = self.NoteSoftEntity(value); !noted) {
        return Result<Guid>::Failure(noted.Error());
    }

    return Result<Guid>::Success(value);
}

Result<void> ApplyPlanner::ClassifyValues() noexcept {
    if (!plan_.values.TryResize(set_.values.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<uint8> scratch(allocator_);
    for (usize index = 0; index < set_.values.Size(); ++index) {
        const PrefabValueOverride& value = set_.values[index];
        if (IsCarried(PrefabOverrideEntryKind::Value, index)) {
            plan_.values[index] = PrefabApplyClass::Carried;
            continue;
        }

        auto lease = LeaseOf(value.address);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        BeginEntry({PrefabOverrideEntryKind::Value, static_cast<uint32>(index)}, value.address);
        const FieldSchema* top = ApplyPlanFindField(lease.Value().Schema(), value.path[0]);
        flags_.instanceScope =
            top != nullptr && top->editor != nullptr && top->editor->scope == EditScope::Instance;
        const PrefabNodeAddress& address = set_.addresses[value.address - 1];
        flags_.placement =
            value.address <= set_.archetypeNodes && address.instancePath.IsEmpty() &&
            topRoots_.Contains(value.address) &&
            (value.path[0] == relativeTransformField_ || value.path[0] == attachParentField_);

        // SoftEntityId: 단위 끝이 entity 멤버(wire Guid)면 그 값, 아니면 안의 SoftEntityId를
        // 걷는다.
        if (value.path.Size() > 1 && value.path[value.path.Size() - 1] == softEntityField_ &&
            value.wireType == static_cast<uint32>(WireType::Guid)) {
            auto reader = ArchiveReader::Create(value.payload.View());
            if (!reader) {
                return Result<void>::Failure(reader.Error());
            }

            auto guid = reader.Value().ReadGuid();
            if (!guid) {
                return Result<void>::Failure(ErrorCode::CorruptData);
            }

            if (auto noted = NoteSoftEntity(guid.Value()); !noted) {
                return noted;
            }
        } else {
            scratch.Clear();
            if (!scratch.TryAppend(value.payload.View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto walked = RewriteWireValueGuids(
                    allocator_, value.wireType, Span<uint8>(scratch.Data(), scratch.Size()),
                    GeneratedType<SoftEntityId>::Id(), softEntityField_,
                    &ApplyPlanner::OnSoftEntity, this);
                !walked) {
                return Result<void>::Failure(walked.Error());
            }
        }

        auto visited =
            VisitUnitReferenceSlots(allocator_, registry_.Types(), lease.Value(), value.path.View(),
                                    ReferenceUnitSlot::Whole, value.wireType, value.payload.View(),
                                    &ApplyPlanner::OnSlot, this);
        if (!visited) {
            return Result<void>::Failure(visited.Error());
        }

        // 걷지 못한 자리의 참조는 층을 판정할 수 없다.
        if (visited.Value().unknownMembers != 0 && !plan_.variant) {
            flags_.crossLayer = true;
        }

        plan_.values[index] = Pick(flags_);
        if (auto linked = FinishLinks(); !linked) {
            return linked;
        }
    }

    return Result<void>::Success();
}

Result<void> ApplyPlanner::ClassifyKeys() noexcept {
    if (!plan_.keys.TryResize(set_.keys.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // key 항목의 값은 key 단위 Map 값 종류(정수·문자열 등)라 참조·SoftEntityId가 없다.
    for (usize index = 0; index < set_.keys.Size(); ++index) {
        const PrefabKeyOverride& key = set_.keys[index];
        if (IsCarried(PrefabOverrideEntryKind::Key, index)) {
            plan_.keys[index] = PrefabApplyClass::Carried;
            continue;
        }

        auto lease = LeaseOf(key.address);
        if (!lease) {
            return Result<void>::Failure(lease.Error());
        }

        const FieldSchema* top = ApplyPlanFindField(lease.Value().Schema(), key.path[0]);
        const bool instance =
            top != nullptr && top->editor != nullptr && top->editor->scope == EditScope::Instance;
        plan_.keys[index] =
            instance ? PrefabApplyClass::InstanceScope : PrefabApplyClass::Applicable;
    }

    return Result<void>::Success();
}

Result<void> ApplyPlanner::ClassifyAdded() noexcept {
    if (!plan_.added.TryResize(set_.added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    Array<uint8> scratch(allocator_);
    for (usize index = 0; index < set_.added.Size(); ++index) {
        const PrefabAddedNode& node = set_.added[index];
        if (IsCarried(PrefabOverrideEntryKind::Added, index)) {
            plan_.added[index] = PrefabApplyClass::Carried;
            continue;
        }

        const uint32 address = static_cast<uint32>(set_.archetypeNodes + index + 1);
        BeginEntry({PrefabOverrideEntryKind::Added, static_cast<uint32>(index)}, address);
        // NestedInstance는 record가 없다(prefab·transform만 — 통째로 새 중첩 배치가 된다).
        if (!node.record.IsEmpty()) {
            scratch.Clear();
            if (!scratch.TryAppend(node.record.View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            if (auto walked =
                    RewriteRecordGuids(allocator_, Span<uint8>(scratch.Data(), scratch.Size()),
                                       GeneratedType<SoftEntityId>::Id(), softEntityField_,
                                       &ApplyPlanner::OnSoftEntity, this);
                !walked) {
                return Result<void>::Failure(walked.Error());
            }

            auto visited = VisitRecordReferenceSlots(
                allocator_, registry_.Types(), node.record.View(), &ApplyPlanner::OnSlot, this);
            if (!visited) {
                return Result<void>::Failure(visited.Error());
            }

            if (visited.Value().unknownMembers != 0 && !plan_.variant) {
                flags_.crossLayer = true;
            }
        }

        plan_.added[index] = Pick(flags_);
        if (auto linked = FinishLinks(); !linked) {
            return linked;
        }
    }

    return Result<void>::Success();
}

// 고르기 닫힘 상태다(종류마다 포함·직접 고름 표지).
struct SelectionMarks {
    explicit SelectionMarks(Allocator& allocator) noexcept
        : values(allocator), keys(allocator), added(allocator), removed(allocator),
          directValues(allocator), directKeys(allocator), directAdded(allocator),
          directRemoved(allocator) {
    }

    Array<uint8> values;
    Array<uint8> keys;
    Array<uint8> added;
    Array<uint8> removed;
    Array<uint8> directValues;
    Array<uint8> directKeys;
    Array<uint8> directAdded;
    Array<uint8> directRemoved;
};

// 항목 ref의 대상 노드 주소 번호다.
uint32 EntryAddress(const PrefabApplyPlan& plan, PrefabOverrideEntryRef ref) noexcept {
    const PrefabOverrideSet& set = plan.set;
    switch (ref.kind) {
    case PrefabOverrideEntryKind::Value:
        return set.values[ref.entry].address;
    case PrefabOverrideEntryKind::Key:
        return set.keys[ref.entry].address;
    case PrefabOverrideEntryKind::Added:
        return static_cast<uint32>(set.archetypeNodes + ref.entry + 1);
    case PrefabOverrideEntryKind::Removed:
        return set.removed[ref.entry];
    case PrefabOverrideEntryKind::CrossReference:
        // 고르기 검사가 먼저 거부한다(집합 항목이 아니다).
        break;
    }

    return 0;
}

PrefabApplyClass EntryClass(const PrefabApplyPlan& plan, PrefabOverrideEntryRef ref) noexcept {
    switch (ref.kind) {
    case PrefabOverrideEntryKind::Value:
        return plan.values[ref.entry];
    case PrefabOverrideEntryKind::Key:
        return plan.keys[ref.entry];
    case PrefabOverrideEntryKind::Added:
        return plan.added[ref.entry];
    case PrefabOverrideEntryKind::Removed:
        return plan.removed[ref.entry];
    case PrefabOverrideEntryKind::CrossReference:
        break;
    }

    return PrefabApplyClass::CrossLayer;
}

PrefabOverrideIssue SkippedIssue(const PrefabApplyPlan& plan, PrefabOverrideEntryRef ref) noexcept {
    PrefabOverrideIssue issue;
    issue.code = AssetDiagnosticCode::PrefabApplySkipped;
    issue.kind = ref.kind;
    issue.entry = ref.entry;
    const uint32 address = EntryAddress(plan, ref);
    if (address != 0 && address <= plan.set.addresses.Size()) {
        issue.node = plan.set.addresses[address - 1].node;
        issue.path = plan.paths[address - 1];
    }

    return issue;
}

// 주소마다 그 층 머리인 추가 중첩 G의 추가 항목 위치를 out에 둔다(없으면 set.added.Size() —
// 16.29.11절 닫힘 보강: G 층 노드는 G가 있어야 있다). 원형 주소는 경로 머리, 추가 주소는 부모의
// 것(부모가 늘 앞), 최상위 추가 노드는 없음이다. 오류: 할당 실패.
Result<void> BuildNestedPull(const PrefabOverrideSet& set, Array<usize>& out) noexcept {
    if (!out.TryResize(set.addresses.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const uint32 archetypeNodes = set.archetypeNodes;
    const auto nestedOfHead = [&](const Guid& head) noexcept -> usize {
        for (usize index = 0; index < set.added.Size(); ++index) {
            const PrefabAddedNode& node = set.added[index];
            if (node.kind == PrefabAddedNodeKind::NestedInstance && node.parent == 0 &&
                set.addresses[archetypeNodes + index].node == head) {
                return index;
            }
        }

        return set.added.Size();
    };
    for (usize index = 0; index < set.addresses.Size(); ++index) {
        if (index < archetypeNodes) {
            const Array<Guid>& path = set.addresses[index].instancePath;
            out[index] = path.IsEmpty() ? set.added.Size() : nestedOfHead(path[0]);
        } else {
            const uint32 parent = set.added[index - archetypeNodes].parent;
            out[index] = parent == 0 || parent > index ? set.added.Size() : out[parent - 1];
        }
    }

    return Result<void>::Success();
}

// plan 분류 표 길이가 집합과 같은지다(아니면 Error 로그).
bool SelectionTablesMatch(const PrefabApplyPlan& plan) noexcept {
    const PrefabOverrideSet& set = plan.set;
    if (plan.values.Size() != set.values.Size() || plan.keys.Size() != set.keys.Size() ||
        plan.added.Size() != set.added.Size() || plan.removed.Size() != set.removed.Size() ||
        plan.paths.Size() != set.addresses.Size()) {
        Log::Error(LogPrefabApplyPlan,
                   "Prefab apply selection got a plan whose class tables do not match its set");
        return false;
    }

    return true;
}

// 길이 count인 항등 출처 표를 out에 둔다.
Result<void> FillIdentityOrigins(Array<uint32>& out, usize count) noexcept {
    if (!out.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < count; ++index) {
        out[index] = static_cast<uint32>(index);
    }

    return Result<void>::Success();
}

// 길이 count이고 모두 0번 목표인 닿는 목표 표를 out에 둔다.
Result<void> FillRootTargets(Array<uint32>& out, usize count) noexcept {
    if (!out.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (uint32& target : out) {
        target = 0;
    }

    return Result<void>::Success();
}

// 공급 없는 plan의 목표 표다(P 하나 — 모든 항목이 0번 목표).
Result<void> FillRootOnlyTargets(const PrefabInstanceRecord& record,
                                 PrefabApplyPlan& out) noexcept {
    PrefabApplyTarget root(out.targets.GetAllocator());
    root.asset = record.asset;
    root.revision = record.resolvedRevision;
    root.variant = out.variant;
    if (auto pushed = out.targets.TryPushBack(Move(root)); !pushed) {
        return pushed;
    }

    const PrefabOverrideSet& set = out.set;
    if (auto ok = FillRootTargets(out.valueTargets, set.values.Size()); !ok) {
        return ok;
    }

    if (auto ok = FillRootTargets(out.keyTargets, set.keys.Size()); !ok) {
        return ok;
    }

    if (auto ok = FillRootTargets(out.addedTargets, set.added.Size()); !ok) {
        return ok;
    }

    return FillRootTargets(out.removedTargets, set.removed.Size());
}

// 모은 out을 분류하고 목표 표를 채운다(target이 0이 아니면 목표 기준 plan으로 바꾼다 — 16.29.13절).
Result<void> FinishApplyPlan(PrefabWorld& prefabs, const PrefabInstanceRecord& record,
                             const PrefabApplyPlanInput& input,
                             const HashMap<ObjectHandle, uint32>& numbers,
                             Span<const uint32> topRoots, PrefabApplyPlan& out,
                             Array<PrefabOverrideIssue>* issues,
                             AssetDiagnostic* failure) noexcept {
    Allocator& allocator = prefabs.GetAllocator();
    World& world = prefabs.GetWorld();
    if (input.archetypes == nullptr && input.target != 0) {
        Log::Error(LogPrefabApplyPlan,
                   "Prefab {Prefab} apply plan for target {Target} needs an archetype supply",
                   record.asset.value, input.target);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 목표 기준이면 낡은 I를 먼저 거부한다(목표 표는 지금 공급, S는 I 추적 원형 — 섞이면 안 된다).
    if (input.target != 0) {
        auto changed = prefab_editor_detail::PrefabInstanceArchetypeChanged(*input.archetypes,
                                                                            record, failure);
        if (!changed) {
            return Result<void>::Failure(changed.Error());
        }

        if (changed.Value()) {
            Log::Error(LogPrefabApplyPlan,
                       "Prefab {Prefab} instance {Instance} uses an outdated archetype; rebase it "
                       "before applying to an inner prefab",
                       record.asset.value, record.instanceGuid);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    // 층은 원형 노드 주소의 경로 머리로 정한다 — 옛 주소(주소 별칭)는 정규 주소로 바꾼 뒤
    // 분류한다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절). 주소 번호와 항목 번호는 그대로라
    // numbers·carried 표가 맞다.
    if (record.archetype->HasAddressAliases()) {
        PrefabOverrideSet canonical(out.set.addresses.GetAllocator());
        if (auto made =
                CanonicalizePrefabOverrideSet(*record.archetype, out.set, canonical, failure);
            !made) {
            Log::Error(LogPrefabApplyPlan,
                       "Prefab {Prefab} instance {Instance} apply plan could not canonicalize "
                       "aliased addresses: {Error}",
                       record.asset.value, record.instanceGuid, ErrorCodeName(made.Error()));
            return made;
        }

        out.set = Move(canonical);
    }

    Array<prefab_editor_detail::PrefabApplyReference> references(allocator);
    {
        ObjectAccessScope scope(world.Access());
        if (auto ran = prefab_editor_detail::ClassifyPrefabApplyPlan(
                allocator, world, *record.archetype, out, numbers, topRoots, &references);
            !ran) {
            return ran;
        }
    }

    const PrefabOverrideSet& set = out.set;
    if (auto ok = FillIdentityOrigins(out.valueOrigins, set.values.Size()); !ok) {
        return ok;
    }

    if (auto ok = FillIdentityOrigins(out.keyOrigins, set.keys.Size()); !ok) {
        return ok;
    }

    if (auto ok = FillIdentityOrigins(out.addedOrigins, set.added.Size()); !ok) {
        return ok;
    }

    if (auto ok = FillIdentityOrigins(out.removedOrigins, set.removed.Size()); !ok) {
        return ok;
    }

    if (input.archetypes == nullptr) {
        return FillRootOnlyTargets(record, out);
    }

    if (auto built = prefab_editor_detail::BuildPrefabApplyTargets(
            allocator, *input.archetypes, *record.archetype, out, references.View());
        !built) {
        return built;
    }

    if (input.target == 0) {
        return Result<void>::Success();
    }

    if (input.target >= out.targets.Size()) {
        Log::Error(LogPrefabApplyPlan,
                   "Prefab {Prefab} apply plan target {Target} is outside its {Count} targets",
                   record.asset.value, input.target, out.targets.Size());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const PrefabApplyTarget& chosen = out.targets[input.target];
    auto source = input.archetypes->resolve(chosen.asset, failure, input.archetypes->user);
    if (!source) {
        Log::Error(LogPrefabApplyPlan,
                   "Prefab {Prefab} apply plan could not resolve its target prefab {Target}: "
                   "{Error}",
                   record.asset.value, chosen.asset.value, ErrorCodeName(source.Error()));
        return Result<void>::Failure(source.Error());
    }

    const PrefabArchetype* target = source.Value().archetype.Get();
    if (target == nullptr || target->Asset() != chosen.asset ||
        target->ResolvedRevision() != chosen.revision) {
        Log::Error(LogPrefabApplyPlan,
                   "Prefab {Prefab} apply plan target prefab {Target} changed while planning",
                   record.asset.value, chosen.asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PrefabApplyPlan retargeted(allocator);
    prefab_editor_detail::PrefabApplyRetargetInput retarget;
    retarget.base = &out;
    retarget.references = references.View();
    retarget.instance = record.archetype.Get();
    retarget.target = target;
    retarget.targetIndex = input.target;
    retarget.numbers = &numbers;
    retarget.topRoots = topRoots;
    {
        ObjectAccessScope scope(world.Access());
        if (auto made = prefab_editor_detail::RetargetPrefabApplyPlan(allocator, world, retarget,
                                                                      retargeted, issues);
            !made) {
            return made;
        }
    }

    out = Move(retargeted);
    return Result<void>::Success();
}

} // namespace

Result<void> PlanPrefabApply(PrefabWorld& prefabs, PrefabInstanceId instance,
                             const PrefabApplyPlanInput& input, PrefabApplyPlan& out,
                             Array<PrefabOverrideIssue>* issues,
                             AssetDiagnostic* failure) noexcept {
    ClearApplyPlan(out);
    if (!instance.IsValid()) {
        Log::Error(LogPrefabApplyPlan,
                   "Prefab apply plan needs a tracked instance; an untracked spawn keeps no "
                   "instance entry");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    const PrefabInstanceRecord* record = prefabs.FindInstance(instance);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    Allocator& allocator = prefabs.GetAllocator();
    HashMap<ObjectHandle, uint32> numbers(allocator);
    Array<uint32> topRoots(allocator);
    Array<PrefabOverrideIssue> collected(allocator);
    PrefabCollectInput collect;
    collect.instanceGuid = record->instanceGuid;
    collect.entityFrame = record->entityFrame.View();
    collect.nodes = record->nodes.View();
    collect.added = record->added.View();
    collect.addedRoots = input.capture.addedRoots;
    collect.guids = input.capture.guids;
    collect.explicitOverrides = input.capture.explicitOverrides;
    collect.numbers = &numbers;
    collect.spawned = &record->overrides;
    collect.carried.set = &record->overrides;
    collect.carried.entries = record->unapplied.View();
    collect.carried.incomplete = record->unappliedIncomplete;
    collect.lostNodes = record->lostNodes.View();
    collect.carriedOut = &out.carried;
    collect.topRoots = &topRoots;
    auto collectedOk =
        CollectPrefabOverrides(prefabs, *record->archetype, collect, out.set, &collected, failure);
    // 수집 진단은 성공·실패 모두 호출자에게 넘긴다(null이면 로그).
    if (issues != nullptr) {
        if (!issues->TryAppend(collected.View())) {
            ClearApplyPlan(out);
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    } else {
        LogPrefabOverrideIssues(record->asset, collected.View());
    }

    if (!collectedOk) {
        ClearApplyPlan(out);
        return collectedOk;
    }

    // 올리기와 variant 만들기는 임시 World의 객체로 저장하므로 이 데이터를 볼 수 있는 것은
    // 여기뿐이다.
    if (auto checked =
            RefusePrefabInstanceNativeEditData(prefabs.GetWorld(), numbers, record->asset, failure);
        !checked) {
        ClearApplyPlan(out);
        return checked;
    }

    out.variant = input.variant;
    out.instanceGuid = record->instanceGuid;
    out.asset = record->asset;
    out.resolvedRevision = record->resolvedRevision;
    for (const PrefabOverrideIssue& issue : collected) {
        if (issue.code == AssetDiagnosticCode::PrefabOverridePathInvalid) {
            if (auto pushed = out.skippedStates.TryPushBack(issue); !pushed) {
                ClearApplyPlan(out);
                return pushed;
            }
        }
    }

    if (auto planned = FinishApplyPlan(prefabs, *record, input, numbers, topRoots.View(), out,
                                       issues, failure);
        !planned) {
        ClearApplyPlan(out);
        return planned;
    }

    return Result<void>::Success();
}

Result<void> ClosePrefabApplySelection(const PrefabApplyPlan& plan,
                                       Span<const PrefabOverrideEntryRef> selected,
                                       Array<PrefabOverrideEntryRef>& closed,
                                       Array<PrefabOverrideIssue>* issues) noexcept {
    closed.Clear();
    const PrefabOverrideSet& set = plan.set;
    if (!SelectionTablesMatch(plan)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = closed.GetAllocator();
    SelectionMarks marks(allocator);
    if (!marks.values.TryResize(set.values.Size()) || !marks.keys.TryResize(set.keys.Size()) ||
        !marks.added.TryResize(set.added.Size()) || !marks.removed.TryResize(set.removed.Size()) ||
        !marks.directValues.TryResize(set.values.Size()) ||
        !marks.directKeys.TryResize(set.keys.Size()) ||
        !marks.directAdded.TryResize(set.added.Size()) ||
        !marks.directRemoved.TryResize(set.removed.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const auto table = [&marks](PrefabOverrideEntryKind kind,
                                bool direct) noexcept -> Array<uint8>& {
        switch (kind) {
        case PrefabOverrideEntryKind::Value:
            return direct ? marks.directValues : marks.values;
        case PrefabOverrideEntryKind::Key:
            return direct ? marks.directKeys : marks.keys;
        case PrefabOverrideEntryKind::Added:
            return direct ? marks.directAdded : marks.added;
        case PrefabOverrideEntryKind::Removed:
        case PrefabOverrideEntryKind::CrossReference:
            break;
        }

        return direct ? marks.directRemoved : marks.removed;
    };

    const auto report = [&](PrefabOverrideEntryRef ref) noexcept -> Result<void> {
        if (issues == nullptr) {
            return Result<void>::Success();
        }

        return issues->TryPushBack(SkippedIssue(plan, ref));
    };

    // 고른 항목: 범위를 보고, 비올림이면 빼고 알린다.
    const auto pick = [&](PrefabOverrideEntryRef ref) noexcept -> Result<void> {
        // 고를 수 있는 종류는 집합의 네 목록이다(CrossReference 행은 집합 항목이 아니다).
        if (ref.kind > PrefabOverrideEntryKind::Removed) {
            Log::Error(LogPrefabApplyPlan,
                       "Prefab apply selection kind {Kind} is not an override set entry kind",
                       static_cast<uint32>(ref.kind));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        Array<uint8>& direct = table(ref.kind, true);
        if (ref.entry >= direct.Size()) {
            Log::Error(LogPrefabApplyPlan,
                       "Prefab apply selection entry {Entry} of kind {Kind} is out of range",
                       ref.entry, static_cast<uint32>(ref.kind));
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (direct[ref.entry] != 0) {
            return Result<void>::Success();
        }

        direct[ref.entry] = 1;
        if (EntryClass(plan, ref) != PrefabApplyClass::Applicable) {
            return report(ref);
        }

        table(ref.kind, false)[ref.entry] = 1;
        return Result<void>::Success();
    };

    if (selected.IsEmpty()) {
        const PrefabOverrideEntryKind kinds[] = {
            PrefabOverrideEntryKind::Value, PrefabOverrideEntryKind::Key,
            PrefabOverrideEntryKind::Added, PrefabOverrideEntryKind::Removed};
        for (const PrefabOverrideEntryKind kind : kinds) {
            const usize count = table(kind, true).Size();
            for (usize entry = 0; entry < count; ++entry) {
                const PrefabOverrideEntryRef ref{kind, static_cast<uint32>(entry)};
                if (EntryClass(plan, ref) == PrefabApplyClass::Applicable) {
                    table(kind, true)[entry] = 1;
                    table(kind, false)[entry] = 1;
                }
            }
        }
    } else {
        for (const PrefabOverrideEntryRef& ref : selected) {
            if (auto picked = pick(ref); !picked) {
                return picked;
            }
        }
    }

    // 고정점까지 넓힌다(추가 항목은 부모가 늘 앞이라 한 바퀴에 사슬 하나가 닫힌다).
    const uint32 archetypeNodes = set.archetypeNodes;
    const auto addedOf = [&](uint32 address) noexcept -> usize {
        return address > archetypeNodes ? static_cast<usize>(address - archetypeNodes - 1)
                                        : set.added.Size();
    };

    // 주소마다 그 층 머리인 추가 중첩 G의 추가 항목 위치다.
    Array<usize> nestedPull(allocator);
    if (auto built = BuildNestedPull(set, nestedPull); !built) {
        return built;
    }

    for (bool changed = true; changed;) {
        changed = false;
        const auto include = [&](Array<uint8>& marked, usize entry) noexcept {
            if (entry < marked.Size() && marked[entry] == 0) {
                marked[entry] = 1;
                changed = true;
            }
        };

        // 추가 중첩 G 층의 항목은 G 추가 항목을 끈다.
        const auto pullNested = [&](uint32 address) noexcept {
            if (address != 0 && address <= nestedPull.Size()) {
                include(marks.added, nestedPull[address - 1]);
            }
        };
        for (usize index = 0; index < set.values.Size(); ++index) {
            if (marks.values[index] != 0) {
                pullNested(set.values[index].address);
            }
        }

        for (usize index = 0; index < set.keys.Size(); ++index) {
            if (marks.keys[index] != 0) {
                pullNested(set.keys[index].address);
            }
        }

        for (usize index = 0; index < set.added.Size(); ++index) {
            if (marks.added[index] != 0) {
                pullNested(static_cast<uint32>(archetypeNodes + index + 1));
            }
        }

        for (usize index = 0; index < set.removed.Size(); ++index) {
            if (marks.removed[index] != 0) {
                pullNested(set.removed[index]);
            }
        }

        // 조상: 들어온 추가 항목의 부모 추가 항목(뒤에서 앞으로 — 한 바퀴에 끝까지 오른다).
        for (usize index = set.added.Size(); index-- > 0;) {
            if (marks.added[index] != 0) {
                include(marks.added, addedOf(set.added[index].parent));
            }
        }

        // 자손: 부모 추가 항목이 들어왔으면 그 아래도.
        for (usize index = 0; index < set.added.Size(); ++index) {
            const usize parent = addedOf(set.added[index].parent);
            if (parent < set.added.Size() && marks.added[parent] != 0) {
                include(marks.added, index);
            }
        }

        // 값·key 항목과 그 주소의 추가 항목은 함께 간다.
        for (usize index = 0; index < set.values.Size(); ++index) {
            const usize added = addedOf(set.values[index].address);
            if (added < set.added.Size()) {
                if (marks.values[index] != 0) {
                    include(marks.added, added);
                } else if (marks.added[added] != 0) {
                    include(marks.values, index);
                }
            }
        }

        for (usize index = 0; index < set.keys.Size(); ++index) {
            const usize added = addedOf(set.keys[index].address);
            if (added < set.added.Size()) {
                if (marks.keys[index] != 0) {
                    include(marks.added, added);
                } else if (marks.added[added] != 0) {
                    include(marks.keys, index);
                }
            }
        }

        // 참조: 들어온 항목이 가리킨 추가 항목.
        for (const PrefabApplyLink& link : plan.links) {
            const Array<uint8>& from = table(link.from.kind, false);
            if (link.from.entry < from.Size() && from[link.from.entry] != 0) {
                include(marks.added, link.added);
            }
        }
    }

    // 끌려온 비올림 항목이 있으면 전체 실패다(모두 알린다).
    usize pulled = 0;
    const PrefabOverrideEntryKind kinds[] = {
        PrefabOverrideEntryKind::Value, PrefabOverrideEntryKind::Key,
        PrefabOverrideEntryKind::Added, PrefabOverrideEntryKind::Removed};
    for (const PrefabOverrideEntryKind kind : kinds) {
        const Array<uint8>& marked = table(kind, false);
        for (usize entry = 0; entry < marked.Size(); ++entry) {
            const PrefabOverrideEntryRef ref{kind, static_cast<uint32>(entry)};
            if (marked[entry] != 0 && EntryClass(plan, ref) != PrefabApplyClass::Applicable) {
                ++pulled;
                // 직접 고른 항목은 고를 때 이미 알렸다(한 항목에 진단 하나).
                if (table(kind, true)[entry] != 0) {
                    continue;
                }

                if (auto reported = report(ref); !reported) {
                    return reported;
                }
            }
        }
    }

    if (pulled != 0) {
        Log::Error(LogPrefabApplyPlan,
                   "Prefab apply selection pulls {Count} entries that cannot be applied (added "
                   "nodes and their references move together); deselect the entries that need "
                   "them",
                   pulled);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PrefabOverrideEntryKind kind : kinds) {
        const Array<uint8>& marked = table(kind, false);
        for (usize entry = 0; entry < marked.Size(); ++entry) {
            if (marked[entry] != 0) {
                if (auto pushed = closed.TryPushBack(
                        PrefabOverrideEntryRef{kind, static_cast<uint32>(entry)});
                    !pushed) {
                    closed.Clear();
                    return pushed;
                }
            }
        }
    }

    return Result<void>::Success();
}

Result<void> ClosePrefabVariantSelection(const PrefabApplyPlan& plan,
                                         Array<PrefabOverrideEntryRef>& moved,
                                         Array<PrefabOverrideIssue>* issues) noexcept {
    moved.Clear();
    const PrefabOverrideSet& set = plan.set;
    if (!SelectionTablesMatch(plan)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 남는 표다(비올림 항목에서 시작 — 16.30.1절 D2).
    Allocator& allocator = moved.GetAllocator();
    SelectionMarks stay(allocator);
    if (!stay.values.TryResize(set.values.Size()) || !stay.keys.TryResize(set.keys.Size()) ||
        !stay.added.TryResize(set.added.Size()) || !stay.removed.TryResize(set.removed.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const auto table = [&stay](PrefabOverrideEntryKind kind) noexcept -> Array<uint8>& {
        switch (kind) {
        case PrefabOverrideEntryKind::Value:
            return stay.values;
        case PrefabOverrideEntryKind::Key:
            return stay.keys;
        case PrefabOverrideEntryKind::Added:
            return stay.added;
        case PrefabOverrideEntryKind::Removed:
        case PrefabOverrideEntryKind::CrossReference:
            break;
        }

        return stay.removed;
    };

    const PrefabOverrideEntryKind kinds[] = {
        PrefabOverrideEntryKind::Value, PrefabOverrideEntryKind::Key,
        PrefabOverrideEntryKind::Added, PrefabOverrideEntryKind::Removed};
    for (const PrefabOverrideEntryKind kind : kinds) {
        Array<uint8>& marked = table(kind);
        for (usize entry = 0; entry < marked.Size(); ++entry) {
            const PrefabOverrideEntryRef ref{kind, static_cast<uint32>(entry)};
            marked[entry] = EntryClass(plan, ref) != PrefabApplyClass::Applicable ? 1 : 0;
        }
    }

    Array<usize> nestedPull(allocator);
    if (auto built = BuildNestedPull(set, nestedPull); !built) {
        return built;
    }

    const uint32 archetypeNodes = set.archetypeNodes;
    const auto addedOf = [&](uint32 address) noexcept -> usize {
        return address > archetypeNodes ? static_cast<usize>(address - archetypeNodes - 1)
                                        : set.added.Size();
    };

    // 고정점까지 넓힌다: 닫힘이 남는 항목을 끄는 항목도 남는다(끌기 관계를 거꾸로 따른다).
    for (bool changed = true; changed;) {
        changed = false;
        const auto include = [&](Array<uint8>& marked, usize entry) noexcept {
            if (entry < marked.Size() && marked[entry] == 0) {
                marked[entry] = 1;
                changed = true;
            }
        };

        // 추가 중첩 G가 남으면 G 층 항목도 남는다(G 층 항목은 G를 끈다).
        const auto heldByNested = [&](uint32 address) noexcept {
            if (address == 0 || address > nestedPull.Size()) {
                return false;
            }

            const usize nested = nestedPull[address - 1];
            return nested < set.added.Size() && stay.added[nested] != 0;
        };
        for (usize index = 0; index < set.values.Size(); ++index) {
            if (heldByNested(set.values[index].address)) {
                include(stay.values, index);
            }
        }

        for (usize index = 0; index < set.keys.Size(); ++index) {
            if (heldByNested(set.keys[index].address)) {
                include(stay.keys, index);
            }
        }

        for (usize index = 0; index < set.added.Size(); ++index) {
            if (heldByNested(static_cast<uint32>(archetypeNodes + index + 1))) {
                include(stay.added, index);
            }
        }

        for (usize index = 0; index < set.removed.Size(); ++index) {
            if (heldByNested(set.removed[index])) {
                include(stay.removed, index);
            }
        }

        // 추가 조상·자손은 함께 간다(양방향).
        for (usize index = set.added.Size(); index-- > 0;) {
            const usize parent = addedOf(set.added[index].parent);
            if (parent < set.added.Size() && stay.added[index] != 0) {
                include(stay.added, parent);
            }
        }

        for (usize index = 0; index < set.added.Size(); ++index) {
            const usize parent = addedOf(set.added[index].parent);
            if (parent < set.added.Size() && stay.added[parent] != 0) {
                include(stay.added, index);
            }
        }

        // 값·key 항목과 그 주소의 추가 항목은 함께 간다(양방향).
        for (usize index = 0; index < set.values.Size(); ++index) {
            const usize added = addedOf(set.values[index].address);
            if (added < set.added.Size()) {
                if (stay.values[index] != 0) {
                    include(stay.added, added);
                } else if (stay.added[added] != 0) {
                    include(stay.values, index);
                }
            }
        }

        for (usize index = 0; index < set.keys.Size(); ++index) {
            const usize added = addedOf(set.keys[index].address);
            if (added < set.added.Size()) {
                if (stay.keys[index] != 0) {
                    include(stay.added, added);
                } else if (stay.added[added] != 0) {
                    include(stay.keys, index);
                }
            }
        }

        // 참조: 남는 추가 항목을 가리키는 항목도 남는다.
        for (const PrefabApplyLink& link : plan.links) {
            if (link.added < stay.added.Size() && stay.added[link.added] != 0) {
                include(table(link.from.kind), link.from.entry);
            }
        }
    }

    // 닫힘이 붙잡은 올림 항목을 알리고, 나머지를 옮길 목록에 담는다.
    for (const PrefabOverrideEntryKind kind : kinds) {
        const Array<uint8>& marked = table(kind);
        for (usize entry = 0; entry < marked.Size(); ++entry) {
            const PrefabOverrideEntryRef ref{kind, static_cast<uint32>(entry)};
            if (marked[entry] == 0) {
                if (auto pushed = moved.TryPushBack(ref); !pushed) {
                    moved.Clear();
                    return pushed;
                }

                continue;
            }

            if (issues != nullptr && EntryClass(plan, ref) == PrefabApplyClass::Applicable) {
                if (auto pushed = issues->TryPushBack(SkippedIssue(plan, ref)); !pushed) {
                    moved.Clear();
                    return pushed;
                }
            }
        }
    }

    // 계약 검사(16.30.6절 R3): 옮길 목록은 Apply 닫힘에 닫혀 있어야 한다(두 끌기 관계가 갈리면
    // 크게 알린다). 빈 목록은 Apply 닫힘이 "Applicable 전부"로 보므로 넘기지 않는다.
    if (!moved.IsEmpty()) {
        Array<PrefabOverrideEntryRef> closed(allocator);
        auto closedOk = ClosePrefabApplySelection(plan, moved.View(), closed, nullptr);
        bool same = closedOk && closed.Size() == moved.Size();
        for (usize index = 0; same && index < moved.Size(); ++index) {
            same = !(closed[index] < moved[index]) && !(moved[index] < closed[index]);
        }

        if (!same) {
            Log::Error(LogPrefabApplyPlan,
                       "Prefab variant selection is not closed under the apply selection rules; "
                       "the two closures disagree");
            moved.Clear();
            return Result<void>::Failure(closedOk ? ErrorCode::InvalidArgument : closedOk.Error());
        }
    }

    return Result<void>::Success();
}

namespace prefab_editor_detail {

Result<void> ClassifyPrefabApplyPlan(Allocator& allocator, World& world,
                                     const PrefabArchetype& archetype, PrefabApplyPlan& plan,
                                     const HashMap<ObjectHandle, uint32>& numbers,
                                     Span<const uint32> topRoots,
                                     Array<PrefabApplyReference>* references) noexcept {
    ApplyPlanner planner(allocator, world, archetype, plan, numbers, references);
    if (auto ran = planner.Run(topRoots); !ran) {
        Log::Error(LogPrefabApplyPlan, "Prefab apply plan failed: {Error}", ran.Error());
        return ran;
    }

    return Result<void>::Success();
}

} // namespace prefab_editor_detail

namespace {

// 두 목표 표가 같은지다(목표 plan은 P plan 표를 그대로 지닌다).
bool SameApplyTargets(Span<const PrefabApplyTarget> left,
                      Span<const PrefabApplyTarget> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize index = 0; index < left.Size(); ++index) {
        const PrefabApplyTarget& a = left[index];
        const PrefabApplyTarget& b = right[index];
        if (a.asset != b.asset || !(a.revision == b.revision) || a.parent != b.parent ||
            a.step != b.step || a.variant != b.variant || a.prefix.Size() != b.prefix.Size()) {
            return false;
        }

        for (usize step = 0; step < a.prefix.Size(); ++step) {
            if (!(a.prefix[step] == b.prefix[step])) {
                return false;
            }
        }
    }

    return true;
}

// origins가 그 종류 항목 수와 길이가 같고, P plan 번호가 오름차순(겹침 없음)·base 표 안인지다.
bool ApplyOriginsValid(Span<const uint32> origins, usize entries, usize baseEntries) noexcept {
    if (origins.Size() != entries) {
        return false;
    }

    for (usize index = 0; index < origins.Size(); ++index) {
        if (origins[index] >= baseEntries || (index != 0 && origins[index - 1] >= origins[index])) {
            return false;
        }
    }

    return true;
}

// 오름차순 origins에서 entry의 위치다(없으면 origins 수).
usize FindApplyOrigin(Span<const uint32> origins, uint32 entry) noexcept {
    usize low = 0;
    usize high = origins.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (origins[middle] < entry) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    return low < origins.Size() && origins[low] == entry ? low : origins.Size();
}

} // namespace

Result<void> TranslatePrefabApplySelection(const PrefabApplyPlan& base,
                                           const PrefabApplyPlan& target,
                                           Span<const PrefabOverrideEntryRef> fromBase,
                                           Array<PrefabOverrideEntryRef>& out,
                                           Array<PrefabOverrideIssue>* issues) noexcept {
    out.Clear();
    const PrefabOverrideSet& set = target.set;
    // base는 P plan, target은 같은 P plan에서 나온 목표 plan이어야 한다(origins는 P 번호다).
    if (base.target != 0 || target.target == 0 || target.target >= target.targets.Size() ||
        target.instanceGuid != base.instanceGuid || target.asset != base.asset ||
        !SameApplyTargets(base.targets.View(), target.targets.View()) ||
        !ApplyOriginsValid(target.valueOrigins.View(), set.values.Size(), base.set.values.Size()) ||
        !ApplyOriginsValid(target.keyOrigins.View(), set.keys.Size(), base.set.keys.Size()) ||
        !ApplyOriginsValid(target.addedOrigins.View(), set.added.Size(), base.set.added.Size()) ||
        !ApplyOriginsValid(target.removedOrigins.View(), set.removed.Size(),
                           base.set.removed.Size())) {
        Log::Error(LogPrefabApplyPlan,
                   "Prefab {Prefab} apply selection translation needs a root plan and a target "
                   "plan made from it",
                   base.asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const PrefabOverrideEntryRef& ref : fromBase) {
        Span<const uint32> origins;
        usize count = 0;
        switch (ref.kind) {
        case PrefabOverrideEntryKind::Value:
            origins = target.valueOrigins.View();
            count = base.set.values.Size();
            break;
        case PrefabOverrideEntryKind::Key:
            origins = target.keyOrigins.View();
            count = base.set.keys.Size();
            break;
        case PrefabOverrideEntryKind::Added:
            origins = target.addedOrigins.View();
            count = base.set.added.Size();
            break;
        case PrefabOverrideEntryKind::Removed:
            origins = target.removedOrigins.View();
            count = base.set.removed.Size();
            break;
        case PrefabOverrideEntryKind::CrossReference:
            break;
        }

        if (ref.entry >= count) {
            Log::Error(LogPrefabApplyPlan,
                       "Prefab {Prefab} apply selection translation got entry {Entry} outside its "
                       "kind table",
                       base.asset.value, ref.entry);
            out.Clear();
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const usize found = FindApplyOrigin(origins, ref.entry);
        if (found == origins.Size()) {
            if (issues != nullptr) {
                if (auto pushed = issues->TryPushBack(SkippedIssue(base, ref)); !pushed) {
                    out.Clear();
                    return pushed;
                }
            }

            continue;
        }

        if (auto pushed = out.TryPushBack({ref.kind, static_cast<uint32>(found)}); !pushed) {
            out.Clear();
            return pushed;
        }
    }

    out.Sort();
    usize kept = 0;
    for (usize index = 0; index < out.Size(); ++index) {
        if (kept == 0 || !(out[kept - 1] == out[index])) {
            out[kept++] = out[index];
        }
    }

    (void)out.TryResize(kept);
    return Result<void>::Success();
}

} // namespace rocks
