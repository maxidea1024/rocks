#include <Base/Compiler.h>
#include <Base/NumericLimits.h>
#include <Core/Diagnostics/Log.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabSpawn.h>
#include <Serialization/Archive.h>
#include <World/Actor.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

#include "PrefabNodeJudge.h"
#include "PrefabRevertPlanner.h"

// 원형 값 되돌리기 계획·쓰기 부품이다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.2절 PF4f,
// 16-Pf7bInPlace.ko.md 16.24.3절 PF7b).
namespace rocks {

namespace prefab_editor_detail {

namespace {

constexpr LogCategory LogPrefabRevertPlan{"Prefab"};

// 되돌리기 거부 필드 플래그다(spawn이 정하는 복제 제외 — P4-D10, Transient — override 단위가
// 아니다). 명시 Add와 같은 거부다.
constexpr uint32 RevertRejectedFlags =
    PrefabSpawnSkippedFlags | static_cast<uint32>(FieldFlags::Transient);

// 아직 최상위 root를 판정한 노드가 없다는 표지다.
constexpr usize NoTopRootNode = NumericLimits<usize>::Max();

// 실효 이름(도구 이름, 없으면 C++ 이름)이 name인 필드 ID다. 생성 스키마라 늘 있다 — 없으면
// Fatal(거부 검사가 조용히 꺼지지 않게).
Guid RevertFieldId(Span<const FieldSchema> fields, StringView name) noexcept {
    for (const FieldSchema& field : fields) {
        const Span<const char> effective = field.toolName.IsEmpty() ? field.name : field.toolName;
        if (StringView(effective.Data(), effective.Size()) == name) {
            return field.id;
        }
    }

    platform::Fatal("Prefab revert: reflected field missing from generated schema");
}

} // namespace

PrefabRevertPlanner::PrefabRevertPlanner(Allocator& allocator, World& world,
                                         const PrefabArchetype& archetype, const Guid& instanceGuid,
                                         Span<const Guid> entityFrame,
                                         Span<const ObjectHandle> nodes) noexcept
    : allocator_(allocator), world_(world), registry_(world.Objects()), access_(world.Access()),
      archetype_(archetype), instanceGuid_(instanceGuid), entityFrame_(entityFrame), nodes_(nodes),
      table_(allocator), records_(allocator), expected_(allocator), alive_(allocator),
      plans_(allocator), planNodes_(allocator), nodeIndex_(allocator), topRootNode_(NoTopRootNode) {
    entityGuidField_ = RevertFieldId(GeneratedType<Actor>::Schema().fields, "entityGuid");
    rootComponentField_ = RevertFieldId(GeneratedType<Actor>::Schema().fields, "rootComponent");
    relativeTransformField_ =
        RevertFieldId(GeneratedType<SceneComponent>::Schema().fields, "relativeTransform");
    attachParentField_ =
        RevertFieldId(GeneratedType<SceneComponent>::Schema().fields, "attachParent");
    softEntityField_ = RevertFieldId(GeneratedType<SoftEntityId>::Schema().fields, "entity");
}

Result<void> PrefabRevertPlanner::Begin() noexcept {
    if (auto read =
            ReadPrefabArchetypeRecords(allocator_, registry_.Types(), archetype_, table_, records_);
        !read) {
        return read;
    }

    // 원형은 해석 때 노드 정보와 NodeTable을 대조했다 — 다르면 계약 위반이다.
    if (table_.Size() != archetype_.NodeInfo().Size() || nodes_.Size() != table_.Size()) {
        platform::Fatal("Prefab revert: archetype node table differs from node info or handles");
    }

    // 노드 타입·생존은 수집과 같은 판정이다(지운 노드의 자손·같은 프레임 파괴 요청도 지운 노드,
    // 타입이 다르거나 옮긴 노드는 InvalidArgument).
    if (auto judged = JudgePrefabNodes(world_, access_, table_.View(), nodes_, expected_, alive_);
        !judged) {
        return judged;
    }

    // 살아 있는 첫 원형 Actor 노드의 entityGuid가 틀로 계산한 값과 같아야 한다(호출자가 틀을
    // 빠뜨리면 되돌린 SoftEntityId가 조용히 어긋난다 — Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md
    // 16.33.2절 O2).
    for (usize node = 0; node < nodes_.Size(); ++node) {
        if (alive_[node] == 0 || !expected_[node].IsNativeA(NativeTypeKey<Actor>())) {
            continue;
        }

        auto borrowed = registry_.Resolve<Actor>(access_, nodes_[node]);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto value = borrowed.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const Guid expected = PrefabInstanceEntity(
            instanceGuid_, entityFrame_, archetype_.NodeEntity(static_cast<uint32>(node)));
        const Guid actual = value.Value()->GetEntityGuid();
        if (actual != expected) {
            Log::Error(LogPrefabRevertPlan,
                       "Prefab revert instance {InstanceHigh}:{InstanceLow} actor node {Node} has "
                       "entity {Actual}, not {Expected} derived from the given entity frame "
                       "(length {Length}); pass the tracked record's entityFrame",
                       instanceGuid_.high, instanceGuid_.low, node, actual, expected,
                       entityFrame_.Size());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        break;
    }

    return Result<void>::Success();
}

Result<NodeBaseline> PrefabRevertPlanner::Baseline(usize node) noexcept {
    const GraphNodeTableEntry& entry = table_[node];
    const bool declared = entry.kind == GraphNodeKindDeclaredSubobject;
    return AcquireNodeBaseline(expected_[node], declared ? &expected_[entry.outer - 1] : nullptr,
                               declared ? entry.subobject : Guid{},
                               ClassDefaultsConfiguration::Editor, allocator_);
}

Result<void> PrefabRevertPlanner::ArchetypeUnit(usize node, Span<const Guid> path, RecordUnit& unit,
                                                bool& found) noexcept {
    if (auto body = FindRecordUnit(allocator_, table_[node].record, path, unit, found); !body) {
        return body;
    }

    if (found) {
        return Result<void>::Success();
    }

    auto baseline = Baseline(node);
    if (!baseline) {
        return Result<void>::Failure(baseline.Error());
    }

    if (!baseline.Value().present) {
        return Result<void>::Success();
    }

    return FindRecordUnit(allocator_, baseline.Value().record, path, unit, found);
}

Result<bool> PrefabRevertPlanner::IsTopRoot(usize node) noexcept {
    const uint32 outer = table_[node].outer;
    if (outer == 0 || !expected_[outer - 1].IsNativeA(NativeTypeKey<Actor>())) {
        return Result<bool>::Success(false);
    }

    const Guid rootPath[] = {rootComponentField_};
    RecordUnit unit;
    bool found = false;
    if (auto read = ArchetypeUnit(outer - 1, rootPath, unit, found); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (!found) {
        return Result<bool>::Success(false);
    }

    auto root = ReadReferenceNumber(unit.payload);
    if (!root) {
        return Result<bool>::Failure(root.Error());
    }

    if (root.Value() != node + 1) {
        return Result<bool>::Success(false);
    }

    const Guid parentPath[] = {attachParentField_};
    found = false;
    if (auto read = ArchetypeUnit(node, parentPath, unit, found); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (!found) {
        return Result<bool>::Success(true);
    }

    auto parent = ReadReferenceNumber(unit.payload);
    if (!parent) {
        return Result<bool>::Failure(parent.Error());
    }

    return Result<bool>::Success(parent.Value() == 0);
}

Result<void> PrefabRevertPlanner::CheckUnit(usize node, const FieldSchema& field,
                                            PrefabRevertRejection& rejection) noexcept {
    rejection = PrefabRevertRejection::None;
    const TypeLease& lease = expected_[node];
    const bool actor = lease.IsNativeA(NativeTypeKey<Actor>());
    if (field.id == lease.Schema().subobjectListField || (field.flags & RevertRejectedFlags) != 0 ||
        IsEventField(field) || (actor && field.id == entityGuidField_)) {
        rejection = PrefabRevertRejection::SpawnField;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!(field.id == relativeTransformField_) && !(field.id == attachParentField_)) {
        return Result<void>::Success();
    }

    if (topRootNode_ != node) {
        auto judged = IsTopRoot(node);
        if (!judged) {
            return Result<void>::Failure(judged.Error());
        }

        topRoot_ = judged.Value();
        topRootNode_ = node;
    }

    // 부착 부모는 spawn이 정하고, relativeTransform은 앵커 있는 root만 prefab 공간 값이다(PF5d3 —
    // Docs/Design/Prefab 14.6절).
    if (topRoot_ && (field.id == attachParentField_ || !world_.GetComponentAnchor(nodes_[node]))) {
        rejection = PrefabRevertRejection::TopRoot;
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return Result<void>::Success();
}

Result<ObjectHandle> PrefabRevertPlanner::ResolveNode(void* user, uint32 local) noexcept {
    auto& self = *static_cast<PrefabRevertPlanner*>(user);
    if (local == 0 || local > self.nodes_.Size()) {
        Log::Error(LogPrefabRevertPlan, "Prefab revert archetype reference {Local} is out of range",
                   local);
        return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    }

    // 지운 노드는 null이다(spawn이 지운 노드 참조를 null로 두는 것과 같다).
    return Result<ObjectHandle>::Success(self.alive_[local - 1] != 0 ? self.nodes_[local - 1]
                                                                     : ObjectHandle{});
}

Result<Guid> PrefabRevertPlanner::RemapEntity(Guid entity, void* user) noexcept {
    auto& self = *static_cast<PrefabRevertPlanner*>(user);
    // 원형 값의 SoftEntityId는 펼친 본문 frame(주소 Entity)이다 — 주소 Entity → 노드로 찾는다
    // (15.27절, 빈 경로면 NodeGuid).
    if (self.nodeIndex_.IsEmpty()) {
        const usize count = self.archetype_.NodeInfo().Size();
        for (usize index = 0; index < count; ++index) {
            const Guid address = self.archetype_.NodeEntity(static_cast<uint32>(index));
            if (auto added = self.nodeIndex_.InsertOrAssign(address, index); !added) {
                return Result<Guid>::Failure(added.Error());
            }
        }
    }

    const usize* index = self.nodeIndex_.Find(entity);
    if (index == nullptr || !self.expected_[*index].IsNativeA(NativeTypeKey<Actor>())) {
        return Result<Guid>::Success(entity);
    }

    return Result<Guid>::Success(
        self.alive_[*index] != 0
            ? PrefabInstanceEntity(self.instanceGuid_, self.entityFrame_, entity)
            : Guid{});
}

Result<void> PrefabRevertPlanner::RemapEntities(RevertPlan& plan) noexcept {
    for (RevertOperation& operation : plan.operations) {
        if (operation.kind == RevertOperation::Kind::DecodeValue) {
            // 컨테이너 통째는 payload 안의 모든 SoftEntityId를 제자리에서 바꾼다.
            auto changed = RewriteWireValueGuids(
                allocator_, operation.wire,
                Span<uint8>(operation.payload.Data(), operation.payload.Size()),
                GeneratedType<SoftEntityId>::Id(), softEntityField_, &RemapEntity, this);
            if (!changed) {
                return Result<void>::Failure(changed.Error());
            }

            continue;
        }

        if (operation.kind != RevertOperation::Kind::Write || operation.keyed ||
            operation.stepCount == 0 ||
            !(operation.steps[operation.stepCount - 1].fieldId == softEntityField_) ||
            operation.value.kind != ValueKind::Guid) {
            continue;
        }

        auto entity = RemapEntity(operation.value.guid, this);
        if (!entity) {
            return Result<void>::Failure(entity.Error());
        }

        operation.value.guid = entity.Value();
    }

    return Result<void>::Success();
}

Result<void> PrefabRevertPlanner::AddPlan(usize node, RevertPlan&& plan) noexcept {
    if (plan.operations.IsEmpty()) {
        return Result<void>::Success();
    }

    const Guid top = plan.operations[0].steps[0].fieldId;
    if (!plans_.IsEmpty() && planNodes_.Last() == node && !plans_.Last().operations.IsEmpty() &&
        plans_.Last().operations[0].steps[0].fieldId == top) {
        RevertPlan& previous = plans_.Last();
        if (auto reserved =
                previous.operations.TryReserve(previous.operations.Size() + plan.operations.Size());
            !reserved) {
            return reserved;
        }

        for (RevertOperation& operation : plan.operations) {
            // 예약했으므로 실패하지 않는다.
            (void)previous.operations.TryPushBack(Move(operation));
        }

        return Result<void>::Success();
    }

    if (auto reserved = planNodes_.TryReserve(planNodes_.Size() + 1); !reserved) {
        return reserved;
    }

    if (auto pushed = plans_.TryPushBack(Move(plan)); !pushed) {
        return pushed;
    }

    // 예약했으므로 실패하지 않는다.
    (void)planNodes_.TryPushBack(node);
    return Result<void>::Success();
}

Result<void> PrefabRevertPlanner::PlanUnit(usize node, Span<const Guid> chain,
                                           Span<const PathKey> keys,
                                           PrefabRevertRejection& rejection) noexcept {
    rejection = PrefabRevertRejection::None;
    RecordUnit value;
    bool found = false;
    if (auto read = ArchetypeUnit(node, chain, value, found); !read) {
        return read;
    }

    if (!found) {
        Log::Error(LogPrefabRevertPlan,
                   "Prefab revert archetype node {Node} has no value for the reverted unit", node);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (chain.IsEmpty() || chain.Size() > MaxPropertyPathSteps) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PathStep steps[MaxPropertyPathSteps];
    for (usize step = 0; step < chain.Size(); ++step) {
        steps[step] = PathStep{chain[step]};
    }

    if (!keys.IsEmpty()) {
        steps[chain.Size() - 1].selector = PathSelector::Key;
    }

    const PropertyPath path{Span<const PathStep>(steps, chain.Size()), keys};
    RevertPlan plan(allocator_);
    const RevertBaseline baseline{value.wireType, value.payload, &PrefabRevertPlanner::ResolveNode,
                                  this};
    if (auto planned =
            PlanRevertTo(registry_, access_, nodes_[node], path, baseline, allocator_, plan);
        !planned) {
        if (planned.Error() == ErrorCode::Unsupported) {
            rejection = PrefabRevertRejection::Unplannable;
        }

        return planned;
    }

    if (auto remapped = RemapEntities(plan); !remapped) {
        return remapped;
    }

    return AddPlan(node, Move(plan));
}

void PrefabRevertPlanner::ClearPlans() noexcept {
    plans_.Clear();
    planNodes_.Clear();
}

bool PrefabRevertPlanner::WouldChange(bool& comparable) const noexcept {
#if ROCKS_WITH_EDITOR_DATA
    comparable = true;
    bool changes = false;
    for (usize index = 0; index < plans_.Size(); ++index) {
        for (const RevertOperation& operation : plans_[index].operations) {
            // RevertWouldChange는 이 연산들을 클래스 기본값과 견준다. 원형 값과는 견주지 못한다.
            if (operation.keyed || operation.kind == RevertOperation::Kind::DecodeValue ||
                operation.kind == RevertOperation::Kind::InsertKey ||
                operation.kind == RevertOperation::Kind::EraseKey) {
                comparable = false;
                return false;
            }
        }

        changes = changes || rocks::detail::RevertWouldChange(
                                 registry_, access_, nodes_[planNodes_[index]], plans_[index]);
    }

    return changes;
#else
    comparable = false;
    return false;
#endif
}

Result<void> PrefabRevertPlanner::InstanceUnit(usize node, Span<const Guid> unit, uint32& wire,
                                               Array<uint8>& payload, bool& found) noexcept {
    RecordUnit value;
    found = false;
    if (auto read = ArchetypeUnit(node, unit, value, found); !read || !found) {
        return read;
    }

    wire = value.wireType;
    payload.Clear();
    if (auto copied = payload.TryAppend(value.payload); !copied) {
        return copied;
    }

    if (unit[unit.Size() - 1] == softEntityField_ && wire == static_cast<uint32>(WireType::Guid)) {
        // 단위가 entity 멤버 자체면 RewriteWireValueGuids가 보지 않는다.
        auto reader = ArchiveReader::Create(value.payload);
        if (!reader) {
            return Result<void>::Failure(reader.Error());
        }

        auto stored = reader.Value().ReadGuid();
        if (!stored) {
            return Result<void>::Failure(stored.Error());
        }

        auto entity = RemapEntity(stored.Value(), this);
        if (!entity) {
            return Result<void>::Failure(entity.Error());
        }

        ArchiveWriter writer(allocator_);
        if (auto written = writer.WriteGuid(entity.Value()); !written) {
            return written;
        }

        payload.Clear();
        return payload.TryAppend(writer.View());
    }

    auto changed = RewriteWireValueGuids(
        allocator_, wire, Span<uint8>(payload.Data(), payload.Size()),
        GeneratedType<SoftEntityId>::Id(), softEntityField_, &RemapEntity, this);
    return changed ? Result<void>::Success() : Result<void>::Failure(changed.Error());
}

Guid PrefabRevertPlanner::PlanField(usize plan) const noexcept {
    const RevertPlan& entry = plans_[plan];
    return entry.operations.IsEmpty() ? Guid{} : entry.operations[0].steps[0].fieldId;
}

Result<void> PrefabRevertPlanner::Apply(usize& applied) noexcept {
    applied = 0;
    for (usize index = 0; index < plans_.Size(); ++index) {
        if (auto written =
                ApplyRevert(registry_, access_, nodes_[planNodes_[index]], plans_[index]);
            !written) {
            return written;
        }

        ++applied;
    }

    return Result<void>::Success();
}

} // namespace prefab_editor_detail

} // namespace rocks
