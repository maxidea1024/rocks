#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectAccessContext.h>
#include <Object/OverrideSet.h>
#include <ObjectSerialization/ClassDefaults.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabLimits.h>
#include <Platform/Fatal.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabOverrideRevert.h>
#include <World/Actor.generated.h>
#include <World/Component.generated.h>
#include <World/SceneComponent.generated.h>
#include <World/SoftEntityId.generated.h>
#include <World/World.h>

#include "PrefabNodeJudge.h"

// 원형 값으로 되돌리기다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.2절 PF4f): 단위마다 원형
// 값(본문 노드 Record → 노드 기준 Record)을 기준으로 PlanRevertTo 계획을 모두 만든 뒤 게시된 노드에
// 쓴다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabRevert{"Prefab"};

// 되돌리기 거부 필드 플래그다(spawn이 정하는 복제 제외 — P4-D10, Transient — override 단위가
// 아니다). 명시 Add와 같은 거부다.
constexpr uint32 RevertRejectedFlags =
    PrefabSpawnSkippedFlags | static_cast<uint32>(FieldFlags::Transient);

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

const FieldSchema* FindRevertField(const TypeSchema& schema, const Guid& id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

// 되돌리기 한 번의 문맥이다.
class Reverter {
public:
    Reverter(Allocator& allocator, World& world, const PrefabArchetype& archetype,
             const PrefabCollectInput& input) noexcept
        : allocator_(allocator), world_(world), registry_(world.Objects()), access_(world.Access()),
          archetype_(archetype), input_(input), table_(allocator), expected_(allocator),
          alive_(allocator), plans_(allocator), nodeIndex_(allocator) {
        entityGuidField_ = RevertFieldId(GeneratedType<Actor>::Schema().fields, "entityGuid");
        rootComponentField_ = RevertFieldId(GeneratedType<Actor>::Schema().fields, "rootComponent");
        relativeTransformField_ =
            RevertFieldId(GeneratedType<SceneComponent>::Schema().fields, "relativeTransform");
        attachParentField_ =
            RevertFieldId(GeneratedType<SceneComponent>::Schema().fields, "attachParent");
        softEntityField_ = RevertFieldId(GeneratedType<SoftEntityId>::Schema().fields, "entity");
    }

    Result<void> Run(ObjectHandle node, PropertyPath path,
                     PrefabExplicitOverrides* explicitOverrides,
                     AssetDiagnosticCode& code) noexcept;

private:
    // 원형 노드 node의 단위 path 원형 값이다(본문 Record → 노드 기준 Record).
    Result<void> ArchetypeUnit(usize node, Span<const Guid> path, RecordUnit& unit,
                               bool& found) noexcept;
    // node가 최상위 root(원형 Actor의 원형 rootComponent이고 원형 attachParent가 null)인지다.
    Result<bool> IsTopRoot(usize node) noexcept;
    // 계획의 SoftEntityId 값(원형 Actor 노드 NodeGuid)을 이 인스턴스의 파생 ID로 바꾼다(지운
    // Actor는 빈 값 — spawn 다시 매기기와 같다, Actor 아닌 노드의 NodeGuid는 그대로).
    Result<void> RemapEntities(RevertPlan& plan) noexcept;
    // plan을 plans_에 넣는다: 앞 계획과 최상위 필드가 같으면 그 계획에 연산을 잇는다(비Atomic
    // struct 단위들이 setter를 한 번 부르고 중간 상태를 거치지 않게 — 단위 정렬이라 같은 필드는
    // 붙어 있다).
    Result<void> AddPlan(RevertPlan&& plan) noexcept;

    static Result<ObjectHandle> ResolveNode(void* user, uint32 local) noexcept;

    Allocator& allocator_;
    World& world_;
    ObjectRegistry& registry_;
    ObjectAccessContext access_;
    const PrefabArchetype& archetype_;
    const PrefabCollectInput& input_;
    Array<GraphNodeTableEntry> table_;
    Array<TypeLease> expected_;
    // 원형 노드마다 인스턴스 노드가 살아 있는지다(수집과 같은 판정 — PrefabNodeJudge).
    Array<uint8> alive_;
    Array<RevertPlan> plans_;
    // 원형 NodeGuid → 노드 위치다(SoftEntityId 값이 있을 때만 만든다).
    HashMap<Guid, usize> nodeIndex_;
    Guid entityGuidField_;
    Guid rootComponentField_;
    Guid relativeTransformField_;
    Guid attachParentField_;
    Guid softEntityField_;
};

Result<void> Reverter::ArchetypeUnit(usize node, Span<const Guid> path, RecordUnit& unit,
                                     bool& found) noexcept {
    if (auto body = FindRecordUnit(allocator_, table_[node].record, path, unit, found); !body) {
        return body;
    }

    if (found) {
        return Result<void>::Success();
    }

    const GraphNodeTableEntry& entry = table_[node];
    const bool declared = entry.kind == GraphNodeKindDeclaredSubobject;
    auto baseline = AcquireNodeBaseline(
        expected_[node], declared ? &expected_[entry.outer - 1] : nullptr,
        declared ? entry.subobject : Guid{}, ClassDefaultsConfiguration::Editor, allocator_);
    if (!baseline) {
        return Result<void>::Failure(baseline.Error());
    }

    if (!baseline.Value().present) {
        return Result<void>::Success();
    }

    return FindRecordUnit(allocator_, baseline.Value().record, path, unit, found);
}

Result<bool> Reverter::IsTopRoot(usize node) noexcept {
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

    auto root = prefab_editor_detail::ReadReferenceNumber(unit.payload);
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

    auto parent = prefab_editor_detail::ReadReferenceNumber(unit.payload);
    if (!parent) {
        return Result<bool>::Failure(parent.Error());
    }

    return Result<bool>::Success(parent.Value() == 0);
}

Result<ObjectHandle> Reverter::ResolveNode(void* user, uint32 local) noexcept {
    auto& self = *static_cast<Reverter*>(user);
    if (local == 0 || local > self.input_.nodes.Size()) {
        Log::Error(LogPrefabRevert, "Prefab revert archetype reference {Local} is out of range",
                   local);
        return Result<ObjectHandle>::Failure(ErrorCode::CorruptData);
    }

    // 지운 노드는 null이다(spawn이 지운 노드 참조를 null로 두는 것과 같다).
    return Result<ObjectHandle>::Success(self.alive_[local - 1] != 0 ? self.input_.nodes[local - 1]
                                                                     : ObjectHandle{});
}

Result<void> Reverter::RemapEntities(RevertPlan& plan) noexcept {
    for (RevertOperation& operation : plan.operations) {
        if (operation.kind != RevertOperation::Kind::Write || operation.keyed ||
            operation.stepCount == 0 ||
            !(operation.steps[operation.stepCount - 1].fieldId == softEntityField_) ||
            operation.value.kind != ValueKind::Guid) {
            continue;
        }

        // 원형 값의 SoftEntityId는 펼친 본문 frame(주소 Entity)이다 — 주소 Entity → 노드로 찾는다
        // (15.27절, 빈 경로면 NodeGuid).
        if (nodeIndex_.IsEmpty()) {
            const usize count = archetype_.NodeInfo().Size();
            for (usize index = 0; index < count; ++index) {
                const Guid entity = archetype_.NodeEntity(static_cast<uint32>(index));
                if (auto added = nodeIndex_.InsertOrAssign(entity, index); !added) {
                    return Result<void>::Failure(added.Error());
                }
            }
        }

        const usize* index = nodeIndex_.Find(operation.value.guid);
        if (index == nullptr || !expected_[*index].IsNativeA(NativeTypeKey<Actor>())) {
            continue;
        }

        operation.value.guid = alive_[*index] != 0
                                   ? DerivePrefabEntityId(input_.instanceGuid, operation.value.guid)
                                   : Guid{};
    }

    return Result<void>::Success();
}

Result<void> Reverter::AddPlan(RevertPlan&& plan) noexcept {
    if (plan.operations.IsEmpty()) {
        return Result<void>::Success();
    }

    const Guid top = plan.operations[0].steps[0].fieldId;
    if (!plans_.IsEmpty() && !plans_.Last().operations.IsEmpty() &&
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

    return plans_.TryPushBack(Move(plan));
}

Result<void> Reverter::Run(ObjectHandle node, PropertyPath path,
                           PrefabExplicitOverrides* explicitOverrides,
                           AssetDiagnosticCode& code) noexcept {
    // 1. 입력: node는 nodes 안의 살아 있는 원형 노드다.
    if (node.IsNull()) {
        Log::Error(LogPrefabRevert, "Prefab revert got a null node");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (node.registry != registry_.HandleDomain()) {
        Log::Error(LogPrefabRevert, "Prefab revert node belongs to another registry");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    usize index = input_.nodes.Size();
    for (usize candidate = 0; candidate < input_.nodes.Size() && index == input_.nodes.Size();
         ++candidate) {
        index = input_.nodes[candidate] == node ? candidate : index;
    }

    if (index == input_.nodes.Size()) {
        Log::Error(LogPrefabRevert, "Prefab revert node is not an archetype node of the instance");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto read =
            ReadGraphNodeTable(allocator_, archetype_.Body(), MakePrefabGraphLimits(), table_);
        !read) {
        return read;
    }

    // 원형은 해석 때 노드 정보와 NodeTable을 대조했다 — 다르면 계약 위반이다.
    if (table_.Size() != archetype_.NodeInfo().Size()) {
        platform::Fatal("Prefab revert: archetype node table differs from node info");
    }

    // 노드 타입·생존은 수집과 같은 판정이다(지운 노드의 자손·같은 프레임 파괴 요청도 지운 노드,
    // 타입이 다르거나 옮긴 노드는 InvalidArgument).
    if (auto judged = prefab_editor_detail::JudgePrefabNodes(world_, access_, table_.View(),
                                                             input_.nodes, expected_, alive_);
        !judged) {
        return judged;
    }

    if (alive_[index] == 0) {
        Log::Error(LogPrefabRevert, "Prefab revert node {Node} is destroyed", index);
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 살아 있는 노드의 타입은 원형 노드 타입과 같다(판정이 대조했다).
    const TypeLease& lease = expected_[index];

    // 2. 경로 모양: 필드 단계, 또는 key 단위 필드 한 단계 + key.
    const TypeSchema& schema = lease.Schema();
    const usize count = path.steps.Size();
    const bool keyed = count != 0 && path.steps[count - 1].selector == PathSelector::Key;
    if (count == 0 || path.keys.Size() != (keyed ? 1u : 0u)) {
        Log::Error(
            LogPrefabRevert,
            "Prefab revert path has {Steps} steps and {Keys} keys (a key step needs one key)",
            count, path.keys.Size());
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize step = 0; step + (keyed ? 1 : 0) < count; ++step) {
        if (path.steps[step].selector != PathSelector::None) {
            Log::Error(LogPrefabRevert, "Prefab revert path has an element step");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    const FieldSchema* top = FindRevertField(schema, path.steps[0].fieldId);
    if (top == nullptr) {
        Log::Error(LogPrefabRevert, "Prefab revert path field is not a field of node {Node}",
                   index);
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (keyed && (count != 1 || !IsPrefabKeyField(*top))) {
        Log::Error(LogPrefabRevert, "Prefab revert key step is not on a key unit field");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    // 3. 단위: 정규화하고 거부 단위를 먼저 본다(아무것도 쓰기 전에).
    OverrideSet units(allocator_);
    const PathStep fieldStep{path.steps[0].fieldId};
    const Span<const PathStep> unitPath = keyed ? Span<const PathStep>(&fieldStep, 1) : path.steps;
    if (auto added = AddOverrideUnits(lease, unitPath, units); !added) {
        return added;
    }

    const bool actor = lease.IsNativeA(NativeTypeKey<Actor>());
    bool topRootChecked = false;
    bool topRoot = false;
    for (usize unit = 0; unit < units.Count(); ++unit) {
        const Span<const Guid> chain = units.At(unit);
        const FieldSchema* field = FindRevertField(schema, chain[0]);
        if (field == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        if (field->id == schema.subobjectListField || (field->flags & RevertRejectedFlags) != 0 ||
            IsEventField(*field) || (actor && field->id == entityGuidField_)) {
            Log::Error(LogPrefabRevert,
                       "Prefab revert path reaches a field that spawn sets or that is not an "
                       "override unit");
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (field->id == relativeTransformField_ || field->id == attachParentField_) {
            if (!topRootChecked) {
                auto judged = IsTopRoot(index);
                if (!judged) {
                    return Result<void>::Failure(judged.Error());
                }

                topRoot = judged.Value();
                topRootChecked = true;
            }

            // 부착 부모는 spawn이 정하고, relativeTransform은 앵커 있는 root만 prefab 공간
            // 값이다(PF5d3 — Docs/Design/Prefab 14.6절).
            if (topRoot && (field->id == attachParentField_ || !world_.GetComponentAnchor(node))) {
                Log::Error(LogPrefabRevert,
                           "Prefab revert cannot restore the attachment of a top-level root "
                           "component, or its transform without an instance anchor");
                code = AssetDiagnosticCode::PrefabOverridePathInvalid;
                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }
    }

    // 4. 계획: 단위마다 원형 값으로 PlanRevertTo(모두 만든 뒤 쓴다).
    for (usize unit = 0; unit < units.Count(); ++unit) {
        const Span<const Guid> chain = units.At(unit);
        RecordUnit value;
        bool found = false;
        if (auto read = ArchetypeUnit(index, chain, value, found); !read) {
            return read;
        }

        if (!found) {
            Log::Error(LogPrefabRevert,
                       "Prefab revert archetype node {Node} has no value for the reverted unit",
                       index);
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        PathStep steps[MaxPropertyPathSteps];
        if (chain.Size() > MaxPropertyPathSteps) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        for (usize step = 0; step < chain.Size(); ++step) {
            steps[step] = PathStep{chain[step]};
        }

        if (keyed) {
            steps[0].selector = PathSelector::Key;
        }

        const PropertyPath planPath{Span<const PathStep>(steps, chain.Size()),
                                    keyed ? path.keys : Span<const PathKey>()};
        RevertPlan plan(allocator_);
        const RevertBaseline baseline{value.wireType, value.payload, &Reverter::ResolveNode, this};
        if (auto planned =
                PlanRevertTo(registry_, access_, node, planPath, baseline, allocator_, plan);
            !planned) {
            if (planned.Error() == ErrorCode::Unsupported) {
                Log::Error(LogPrefabRevert,
                           "Prefab revert cannot restore a unit of node {Node} in place (structure "
                           "field or unsupported value)",
                           index);
                code = AssetDiagnosticCode::PrefabOverridePathInvalid;
            }

            return planned;
        }

        if (auto remapped = RemapEntities(plan); !remapped) {
            return remapped;
        }

        if (auto kept = AddPlan(Move(plan)); !kept) {
            return kept;
        }
    }

    // 5. 쓰기: 최상위 필드마다 계획 하나(setter 필드·컨테이너 재생은 그 필드째 원자 — ApplyRevert),
    // 필드 사이는 원자가 아니다(뒤 필드의 쓰기 검증 실패면 앞 필드는 이미 되돌렸다).
    for (const RevertPlan& plan : plans_) {
        if (auto applied = ApplyRevert(registry_, access_, node, plan); !applied) {
            return applied;
        }
    }

    // 6. 명시 표지를 지운다.
    if (explicitOverrides == nullptr) {
        return Result<void>::Success();
    }

    // 명시 항목은 노드 주소로 찾는다(15.27절 PF6d3).
    const PrefabNodeRef address(archetype_.Paths()[archetype_.NodePaths()[index]].path.View(),
                                archetype_.NodeInfo()[index].node);
    if (!keyed) {
        // 같은 lease·경로의 정규화(AddOverrideUnits)를 이미 통과했다 — 실패하면 계약 위반이다(값은
        // 이미 되돌렸으므로 실패로 돌려주지 않는다).
        if (auto removed = explicitOverrides->Remove(address, lease, path.steps); !removed) {
            platform::Fatal("Prefab revert: explicit unit removal failed after normalization");
        }
    }

    // key 하나면 컨테이너 동등 규칙(SamePathKey — Name은 대소문자 무시)으로 같은 명시 key를, key
    // 단위 필드 통째면 그 필드의 명시 key를 모두 지운다(지우면 목록이 바뀌므로 매번 다시 찾는다 —
    // RemoveKey는 key byte를 찾기에만 쓰므로 목록 안 byte를 넘겨도 된다).
    if (keyed || (count == 1 && IsPrefabKeyField(*top))) {
        for (;;) {
            const Span<const PrefabExplicitKey> keys = explicitOverrides->Keys(address);
            const PrefabExplicitKey* match = nullptr;
            for (const PrefabExplicitKey& entry : keys) {
                const PathKey candidate{static_cast<ValueKind>(entry.keyKind), entry.key.View()};
                if (entry.field == top->id &&
                    (!keyed || detail::SamePathKey(candidate, path.keys[0]))) {
                    match = &entry;
                    break;
                }
            }

            if (match == nullptr) {
                break;
            }

            const PathKey key{static_cast<ValueKind>(match->keyKind), match->key.View()};
            explicitOverrides->RemoveKey(address, top->id, key);
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> RevertPrefabOverride(PrefabWorld& prefabs, const PrefabArchetype& archetype,
                                  const PrefabCollectInput& input, ObjectHandle node,
                                  PropertyPath path, PrefabExplicitOverrides* explicitOverrides,
                                  AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    auto fail = [&](ErrorCode error, AssetDiagnosticCode code) noexcept {
        if (failure != nullptr) {
            failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
            failure->error = error;
            failure->asset = archetype.Asset();
        }

        return Result<void>::Failure(error);
    };

    if (archetype.Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabRevert, "Prefab revert needs an editor archetype");
        return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
    }

    if (input.nodes.Size() != archetype.NodeInfo().Size()) {
        Log::Error(LogPrefabRevert,
                   "Prefab revert got {Nodes} node handles for {Expected} archetype nodes",
                   input.nodes.Size(), archetype.NodeInfo().Size());
        return fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::None);
    }

    World& world = prefabs.GetWorld();
    ObjectAccessScope scope(world.Access());
    AssetDiagnosticCode code = AssetDiagnosticCode::None;
    Reverter reverter(prefabs.GetAllocator(), world, archetype, input);
    if (auto ran = reverter.Run(node, path, explicitOverrides, code); !ran) {
        return fail(ran.Error(), code);
    }

    return Result<void>::Success();
}

Result<void> RevertPrefabCarriedEntry(PrefabWorld& prefabs, PrefabInstanceId instance,
                                      PrefabOverrideEntryRef entry) noexcept {
    const PrefabInstanceRecord* record = prefabs.FindInstance(instance);
    if (record == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (entry.kind != PrefabOverrideEntryKind::Value &&
        entry.kind != PrefabOverrideEntryKind::Key &&
        entry.kind != PrefabOverrideEntryKind::Added) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const Span<const PrefabOverrideEntryRef> table = record->unapplied.View();
    bool held = false;
    for (const PrefabOverrideEntryRef& carried : table) {
        held = held || carried == entry;
    }

    if (!held) {
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    if (entry.kind != PrefabOverrideEntryKind::Added) {
        return prefabs.ForgetUnappliedEntry(instance, entry).IsOk()
                   ? Result<void>::Success()
                   : Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 추가 항목: 부모 사슬의 자손(부모가 늘 앞 — 집합 규칙)과 그 주소의 값·key 표지를 함께 뺀다.
    // 표에서 빼는 동안 할당하지 않도록 표 항목마다 판정하고 뒤에서부터 뺀다.
    const PrefabOverrideSet& set = record->overrides;
    const uint32 base = set.archetypeNodes;
    auto inSubtree = [&](uint32 address) noexcept {
        // address가 entry 추가 노드이거나 그 자손인지다(부모 사슬을 거슬러 오른다).
        while (address > base && address <= base + set.added.Size()) {
            if (address == base + entry.entry + 1) {
                return true;
            }

            address = set.added[address - base - 1].parent;
        }

        return false;
    };

    for (usize index = table.Size(); index-- > 0;) {
        // 앞 원소를 빼도 뒤 원소 위치는 그대로라 뒤에서부터 본다(record 표는 ForgetUnappliedEntry가
        // 줄인다 — table span은 같은 저장소다).
        const PrefabOverrideEntryRef carried = record->unapplied[index];
        uint32 address = 0;
        switch (carried.kind) {
        case PrefabOverrideEntryKind::Value:
            address = carried.entry < set.values.Size() ? set.values[carried.entry].address : 0;
            break;
        case PrefabOverrideEntryKind::Key:
            address = carried.entry < set.keys.Size() ? set.keys[carried.entry].address : 0;
            break;
        case PrefabOverrideEntryKind::Added:
            address = carried.entry < set.added.Size() ? base + carried.entry + 1 : 0;
            break;
        default:
            break;
        }

        if (address == 0 || !inSubtree(address)) {
            continue;
        }

        if (!prefabs.ForgetUnappliedEntry(instance, carried).IsOk()) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
