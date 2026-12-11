#include <PrefabEditor/PrefabApplyPlan.h>

#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Meta/EditorMetadata.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabOverrideCollect.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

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
                 PrefabApplyPlan& plan, const HashMap<ObjectHandle, uint32>& numbers) noexcept
        : allocator_(allocator), registry_(world.Objects()), access_(world.Access()),
          archetype_(archetype), plan_(plan), set_(plan.set), numbers_(numbers),
          handles_(allocator), entities_(allocator), topRoots_(allocator) {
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

    Allocator& allocator_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    const PrefabArchetype& archetype_;
    PrefabApplyPlan& plan_;
    PrefabOverrideSet& set_;
    const HashMap<ObjectHandle, uint32>& numbers_;
    // 주소 번호 - 1 → 살아 있는 handle이다(원형에 없거나 지운 주소는 null).
    Array<ObjectHandle> handles_;
    // S 주소 Entity → 주소 번호다(DerivePrefabAddressEntity — 수집이 정규화한 SoftEntityId 값).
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

        const Guid entity = DerivePrefabAddressEntity(address.instancePath.View(), address.node);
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
    collect.nodes = record->nodes.View();
    collect.added = record->added.View();
    collect.addedRoots = input.capture.addedRoots;
    collect.guids = input.capture.guids;
    collect.explicitOverrides = input.capture.explicitOverrides;
    collect.numbers = &numbers;
    collect.spawned = &record->overrides;
    collect.carried.set = &record->overrides;
    collect.carried.entries = record->unapplied.View();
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

    World& world = prefabs.GetWorld();
    ObjectAccessScope scope(world.Access());
    ApplyPlanner planner(allocator, world, *record->archetype, out, numbers);
    if (auto ran = planner.Run(topRoots.View()); !ran) {
        Log::Error(LogPrefabApplyPlan, "Prefab apply plan failed: {Error}", ran.Error());
        ClearApplyPlan(out);
        return ran;
    }

    return Result<void>::Success();
}

Result<void> ClosePrefabApplySelection(const PrefabApplyPlan& plan,
                                       Span<const PrefabOverrideEntryRef> selected,
                                       Array<PrefabOverrideEntryRef>& closed,
                                       Array<PrefabOverrideIssue>* issues) noexcept {
    closed.Clear();
    const PrefabOverrideSet& set = plan.set;
    if (plan.values.Size() != set.values.Size() || plan.keys.Size() != set.keys.Size() ||
        plan.added.Size() != set.added.Size() || plan.removed.Size() != set.removed.Size() ||
        plan.paths.Size() != set.addresses.Size()) {
        Log::Error(LogPrefabApplyPlan,
                   "Prefab apply selection got a plan whose class tables do not match its set");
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

    // 주소마다 그 층 머리인 추가 중첩 G의 추가 항목 위치다(없으면 set.added.Size() — 16.29.11절
    // 닫힘 보강: G 층 노드는 G가 있어야 있다). 원형 주소는 경로 머리, 추가 주소는 부모의 것(부모가
    // 늘 앞), 최상위 추가 노드는 없음이다.
    Array<usize> nestedPull(allocator);
    if (!nestedPull.TryResize(set.addresses.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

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
            nestedPull[index] = path.IsEmpty() ? set.added.Size() : nestedOfHead(path[0]);
        } else {
            const uint32 parent = set.added[index - archetypeNodes].parent;
            nestedPull[index] =
                parent == 0 || parent > index ? set.added.Size() : nestedPull[parent - 1];
        }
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

} // namespace rocks
