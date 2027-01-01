#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ObjectAccessContext.h>
#include <Object/OverrideSet.h>
#include <Platform/Fatal.h>
#include <PrefabEditor/PrefabExplicitOverrides.h>
#include <PrefabEditor/PrefabOverrideRevert.h>
#include <World/World.h>

#include "PrefabRevertPlanner.h"

// 원형 값으로 되돌리기다(Docs/Design/Prefab/10-Pf4Override.ko.md 13.8.2절 PF4f): 단위마다 원형
// 값(본문 노드 Record → 노드 기준 Record)을 기준으로 PlanRevertTo 계획을 모두 만든 뒤 게시된 노드에
// 쓴다(계획·쓰기 부품 PrefabRevertPlanner — PF7b 제자리 갱신과 같이 쓴다).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabRevert{"Prefab"};

const FieldSchema* FindRevertField(const TypeSchema& schema, const Guid& id) noexcept {
    for (const FieldSchema& field : schema.fields) {
        if (field.id == id) {
            return &field;
        }
    }

    return nullptr;
}

// 되돌리기 한 번이다: 입력 검사 → 단위 정규화·거부 검사 → 계획 → 쓰기 → 명시 표지 지우기.
Result<void> RunRevert(Allocator& allocator, World& world, const PrefabArchetype& archetype,
                       const PrefabCollectInput& input, ObjectHandle node, PropertyPath path,
                       PrefabExplicitOverrides* explicitOverrides,
                       AssetDiagnosticCode& code) noexcept {
    using prefab_editor_detail::PrefabRevertRejection;

    // 1. 입력: node는 nodes 안의 살아 있는 원형 노드다.
    if (node.IsNull()) {
        Log::Error(LogPrefabRevert, "Prefab revert got a null node");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (node.registry != world.Objects().HandleDomain()) {
        Log::Error(LogPrefabRevert, "Prefab revert node belongs to another registry");
        return Result<void>::Failure(ErrorCode::WrongContext);
    }

    usize index = input.nodes.Size();
    for (usize candidate = 0; candidate < input.nodes.Size() && index == input.nodes.Size();
         ++candidate) {
        index = input.nodes[candidate] == node ? candidate : index;
    }

    if (index == input.nodes.Size()) {
        Log::Error(LogPrefabRevert, "Prefab revert node is not an archetype node of the instance");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    prefab_editor_detail::PrefabRevertPlanner planner(
        allocator, world, archetype, input.instanceGuid, input.entityFrame, input.nodes);
    if (auto begun = planner.Begin(); !begun) {
        return begun;
    }

    if (!planner.Alive(index)) {
        Log::Error(LogPrefabRevert, "Prefab revert node {Node} is destroyed", index);
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    // 살아 있는 노드의 타입은 원형 노드 타입과 같다(판정이 대조했다).
    const TypeLease& lease = planner.NodeType(index);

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
    OverrideSet units(allocator);
    const PathStep fieldStep{path.steps[0].fieldId};
    const Span<const PathStep> unitPath = keyed ? Span<const PathStep>(&fieldStep, 1) : path.steps;
    if (auto added = AddOverrideUnits(lease, unitPath, units); !added) {
        return added;
    }

    for (usize unit = 0; unit < units.Count(); ++unit) {
        const FieldSchema* field = FindRevertField(schema, units.At(unit)[0]);
        if (field == nullptr) {
            return Result<void>::Failure(ErrorCode::NotFound);
        }

        PrefabRevertRejection rejection = PrefabRevertRejection::None;
        if (auto checked = planner.CheckUnit(index, *field, rejection); !checked) {
            if (rejection == PrefabRevertRejection::SpawnField) {
                Log::Error(LogPrefabRevert,
                           "Prefab revert path reaches a field that spawn sets or that is not an "
                           "override unit");
            } else if (rejection == PrefabRevertRejection::TopRoot) {
                Log::Error(LogPrefabRevert,
                           "Prefab revert cannot restore the attachment of a top-level root "
                           "component, or its transform without an instance anchor");
                code = AssetDiagnosticCode::PrefabOverridePathInvalid;
            }

            return checked;
        }
    }

    // 4. 계획: 단위마다 원형 값으로 PlanRevertTo(모두 만든 뒤 쓴다).
    for (usize unit = 0; unit < units.Count(); ++unit) {
        PrefabRevertRejection rejection = PrefabRevertRejection::None;
        if (auto planned = planner.PlanUnit(index, units.At(unit),
                                            keyed ? path.keys : Span<const PathKey>(), rejection);
            !planned) {
            if (rejection == PrefabRevertRejection::Unplannable) {
                Log::Error(LogPrefabRevert,
                           "Prefab revert cannot restore a unit of node {Node} in place (structure "
                           "field or unsupported value)",
                           index);
                code = AssetDiagnosticCode::PrefabOverridePathInvalid;
            }

            return planned;
        }
    }

    // 5. 쓰기: 최상위 필드마다 계획 하나(setter 필드·컨테이너 재생은 그 필드째 원자 — ApplyRevert),
    // 필드 사이는 원자가 아니다(뒤 필드의 쓰기 검증 실패면 앞 필드는 이미 되돌렸다).
    usize applied = 0;
    if (auto written = planner.Apply(applied); !written) {
        return written;
    }

    // 6. 명시 표지를 지운다.
    if (explicitOverrides == nullptr) {
        return Result<void>::Success();
    }

    // 명시 항목은 노드 주소로 찾는다(15.27절 PF6d3).
    const PrefabNodeRef address(archetype.Paths()[archetype.NodePaths()[index]].path.View(),
                                archetype.NodeInfo()[index].node);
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
    if (auto ran = RunRevert(prefabs.GetAllocator(), world, archetype, input, node, path,
                             explicitOverrides, code);
        !ran) {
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
