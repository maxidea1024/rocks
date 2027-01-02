#include <PrefabEditor/PrefabPlacementCopy.h>

#include "PrefabLevelSpace.h"
#include "PrefabOverrideEntityRemap.h"

#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabInstance.h>
#include <Prefab/PrefabLevelPlacements.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <PrefabEditor/PrefabPlacementSync.h>
#include <World/Actor.generated.h>
#include <World/Actor.h>
#include <World/World.h>

namespace rocks {

namespace {

constexpr LogCategory LogPrefabPlacementCopy{"Prefab"};

// object가 Actor면 그 Entity Guid와 사본의 값을 더한다. node는 노드의 인스턴스 지역 Entity다.
Result<void> AddCopyEntity(World& world, ObjectHandle object, const Guid& node,
                           const Guid& instanceGuid, Array<PrefabCopyEntity>& out) noexcept {
    if (!world.HasActor(object)) {
        return Result<void>::Success();
    }

    auto local =
        world.With<Actor>(object, [](Actor& actor) noexcept { return actor.GetEntityGuid(); });
    if (!local) {
        return Result<void>::Failure(local.Error());
    }

    PrefabCopyEntity entity;
    entity.actor = object;
    entity.ids = EntityRemap{local.Value(), DerivePrefabEntityId(instanceGuid, node)};
    return out.TryPushBack(entity);
}

Result<void> CollectCopyEntities(World& world, const PrefabInstanceRecord& record,
                                 const Guid& instanceGuid, PrefabPlacementCopy& out) noexcept {
    out.entities.Clear();
    for (usize index = 0; index < record.nodes.Size(); ++index) {
        const ObjectHandle object = record.nodes[index];
        if (object.IsNull() || !out.numbers.Contains(object)) {
            continue;
        }

        const Guid node = record.archetype->NodeEntity(static_cast<uint32>(index));
        if (auto added = AddCopyEntity(world, object, node, instanceGuid, out.entities); !added) {
            return added;
        }
    }

    // 더한 노드의 지역 Entity는 그 NodeGuid다.
    const PrefabOverrideSet& set = out.placement.overrides;
    for (const auto& entry : out.numbers) {
        if (entry.value <= set.archetypeNodes || entry.value > set.addresses.Size()) {
            continue;
        }

        if (auto added = AddCopyEntity(world, entry.key, set.addresses[entry.value - 1].node,
                                       instanceGuid, out.entities);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CapturePrefabPlacementCopy(PrefabPlacementSync& sync, PrefabInstanceId source,
                                        const Guid& instanceGuid, PrefabPlacementCopy& out,
                                        Array<PrefabOverrideIssue>* issues,
                                        AssetDiagnostic* failure) noexcept {
    if (instanceGuid == Guid{}) {
        Log::Error(LogPrefabPlacementCopy,
                   "Prefab instance copy needs a non-empty instance guid; an empty guid cannot key "
                   "a tracked instance");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    PrefabWorld& prefabs = sync.Placements().Prefabs();
    PrefabPlacementCaptureInput input;
    // 추적 항목이 없으면(무효·낡은 id) 기본 입력으로 Capture가 그 오류를 낸다.
    if (const PrefabInstanceRecord* record = prefabs.FindInstance(source); record != nullptr) {
        if (auto filled = sync.FillCaptureInput(source, *record, input); !filled) {
            return filled;
        }
    } else {
        input.guids = sync.Guids();
    }

    input.numbers = &out.numbers;
    if (auto made = CapturePrefabPlacement(prefabs, source, input, out.placement, issues, failure);
        !made) {
        return made;
    }

    const PrefabInstanceRecord* record = prefabs.FindInstance(source);
    if (record == nullptr) {
        Log::Error(LogPrefabPlacementCopy,
                   "Prefab instance copy lost its source instance after capture; fill or capture "
                   "must not destroy the tracked instance");
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto collected = CollectCopyEntities(prefabs.GetWorld(), *record, instanceGuid, out);
        !collected) {
        return collected;
    }

    // 공급에 다시 물으면 저장하지 않은 prefab 편집이 사본에만 나타난다. 잃은 노드가 있는 인스턴스는
    // 옛 원형으로 펼치면 그 노드가 돌아올 수 있고, 게임 형태는 lease로 펼쳐야 하므로 다시 묻는다.
    const bool keepsArchetype =
        record->lostNodes.IsEmpty() && record->archetype.Get() != nullptr &&
        record->archetype->Configuration() == ClassDefaultsConfiguration::Editor;
    out.archetype = keepsArchetype ? record->archetype : SharedPtr<const PrefabArchetype>();
    out.level = record->level;
    out.transform = record->transform;
    out.placement.instanceGuid = instanceGuid;
    // 복제본은 새 정체성이라 틀을 비운다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O4).
    out.placement.entityFrame.Clear();
    return Result<void>::Success();
}

Result<void> RemapPrefabCopyEntities(Allocator& scratch, PrefabPlacementCopy& copy,
                                     Span<const EntityRemap> table) noexcept {
    return prefab_editor_detail::RemapPrefabOverrideSetEntities(scratch, copy.placement.overrides,
                                                                table);
}

Result<void> CollectPrefabCopyEntities(Allocator& scratch, const PrefabPlacementCopy& copy,
                                       Array<Guid>& out) noexcept {
    return prefab_editor_detail::CollectPrefabOverrideSetEntities(scratch, copy.placement.overrides,
                                                                  out);
}

Result<PrefabInstanceId> SpawnPrefabPlacementCopy(PrefabLevelPlacements& placements,
                                                  PrefabPlacementCopy& copy,
                                                  const Transform& transform,
                                                  Array<PrefabOverrideIssue>* issues,
                                                  AssetDiagnostic* failure) noexcept {
    auto local =
        prefab_placement_sync::ToLevelSpace(placements.Prefabs().GetWorld(), copy.level, transform);
    if (!local) {
        return Result<PrefabInstanceId>::Failure(local.Error());
    }

    copy.placement.transform = local.Value();
    return copy.archetype
               ? SpawnPrefabPlacementAs(placements, copy.level, copy.placement, copy.archetype,
                                        issues, failure)
               : SpawnPrefabPlacement(placements, copy.level, copy.placement, issues, failure);
}

Result<void> AppendPrefabCopyPairs(const PrefabWorld& prefabs, PrefabInstanceId instance,
                                   const PrefabPlacementCopy& copy,
                                   Array<ObjectReplacement>& out) noexcept {
    if (prefabs.FindInstance(instance) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    if (auto reserved = out.TryReserve(out.Size() + copy.numbers.Count()); !reserved) {
        return reserved;
    }

    const Array<PrefabNodeAddress>& addresses = copy.placement.overrides.addresses;
    for (const auto& entry : copy.numbers) {
        if (entry.value == 0 || entry.value > addresses.Size()) {
            continue;
        }

        // 펼치지 못한 노드는 짝이 없다.
        auto found = FindPrefabNode(prefabs, instance, addresses[entry.value - 1]);
        if (found) {
            (void)out.TryPushBack(ObjectReplacement{entry.key, found.Value()}); // 예약했다
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
