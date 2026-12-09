#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabPlacementRemap.h>
#include <Serialization/Archive.h>
#include <Serialization/Record.h>
#include <World/SoftEntityId.generated.h>

// 레벨 복제의 프리팹 배치 다시 매기기 hook이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절).
namespace rocks {

namespace prefab_placement_remap {

constexpr LogCategory LogPrefabPlacementRemap{"Prefab"};

Guid FindEntityFieldId() noexcept {
    for (const FieldSchema& field : GeneratedType<SoftEntityId>::Schema().fields) {
        if (StringView(field.name.Data(), field.name.Size()) == "entity") {
            return field.id;
        }
    }

    return Guid{};
}

// SoftEntityId::entity 멤버 ID다(정적 스키마라 처음 한 번만 찾는다 — 없으면 빈 Guid).
Guid EntityFieldId() noexcept {
    static const Guid id = FindEntityFieldId();
    return id;
}

// table(from 정렬)에서 value의 새 값이다(없거나 지우기 대응이면 그대로 — RewriteRecordGuids map).
Result<Guid> MapEntity(Guid value, void* user) noexcept {
    const auto& table = *static_cast<const Span<const EntityRemap>*>(user);
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (GuidLess(table[middle].from, value)) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low < table.Size() && table[low].from == value && table[low].to != Guid{}) {
        return Result<Guid>::Success(table[low].to);
    }

    return Result<Guid>::Success(value);
}

Result<Guid> Instance(const InstancedStruct<>& element) noexcept {
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<Guid>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<Guid>::Success(placement->instanceGuid);
}

// 원형 PrefabAsset의 Object 노드 NodeGuid를 out에 더한다. 원형이 없으면 Warning 뒤 성공(더하지
// 않는다).
Result<void> AddArchetypeNodes(const EntityRemapAssets* assets, const PrefabPlacement& placement,
                               Array<Guid>& out) noexcept {
    const AssetId prefab = placement.prefab.asset;
    // 원형을 찾을 수 없는 까닭이다(Warning 문구 — 원인마다 다르게 남긴다).
    const char* missing = nullptr;
    Result<ObjectHandle> found = Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    if (prefab.IsNull()) {
        missing = "the placement names no prefab";
    } else if (assets == nullptr || assets->find == nullptr || assets->registry == nullptr ||
               assets->access == nullptr) {
        missing = "no asset lookup was given";
    } else {
        found = assets->find(assets->user, prefab);
        if (!found && found.Error() == ErrorCode::NotFound) {
            missing = "the prefab is not open";
        }
    }

    if (missing != nullptr) {
        Log::Warning(LogPrefabPlacementRemap,
                     "Prefab {Prefab} of placement {InstanceHigh}:{InstanceLow} cannot be read "
                     "({Reason}); entity references to its expanded actors keep the original ids "
                     "(PrefabPlacementRemapNoPrefab)",
                     prefab.value, placement.instanceGuid.high, placement.instanceGuid.low,
                     missing);
        return Result<void>::Success();
    }

    if (!found) {
        Log::Error(LogPrefabPlacementRemap,
                   "Prefab {Prefab} of placement {InstanceHigh}:{InstanceLow} lookup failed: "
                   "{Error}",
                   prefab.value, placement.instanceGuid.high, placement.instanceGuid.low,
                   ErrorCodeName(found.Error()));
        return Result<void>::Failure(found.Error());
    }

    // 찾기가 성공했는데 null handle이면 assets 계약 위반이다(없으면 NotFound여야 한다).
    if (found.Value().IsNull()) {
        Log::Error(LogPrefabPlacementRemap,
                   "Asset lookup for prefab {Prefab} returned a null object; it must return "
                   "NotFound when the prefab is not open",
                   prefab.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto asset = assets->registry->Resolve<PrefabAsset>(*assets->access, found.Value());
    if (!asset) {
        if (asset.Error() == ErrorCode::TypeMismatch) {
            Log::Error(LogPrefabPlacementRemap,
                       "Placement {InstanceHigh}:{InstanceLow} names asset {Prefab} whose "
                       "representative is not a PrefabAsset",
                       placement.instanceGuid.high, placement.instanceGuid.low, prefab.value);
        } else {
            Log::Error(LogPrefabPlacementRemap,
                       "Prefab {Prefab} of placement {InstanceHigh}:{InstanceLow} could not be "
                       "resolved: {Error}",
                       prefab.value, placement.instanceGuid.high, placement.instanceGuid.low,
                       ErrorCodeName(asset.Error()));
        }

        return Result<void>::Failure(asset.Error());
    }

    auto pointer = asset.Value().Get();
    if (!pointer) {
        return Result<void>::Failure(pointer.Error());
    }

    for (const PrefabNodeInfo& info : pointer.Value()->nodeInfo) {
        if (info.kind == PrefabNodeKind::Object && !out.TryPushBack(info.node)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> Derive(const EntityRemapAssets* assets, const InstancedStruct<>& element, Guid fresh,
                    Array<EntityRemap>& out) noexcept {
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    Array<Guid> nodes(out.GetAllocator());
    if (auto added = AddArchetypeNodes(assets, *placement, nodes); !added) {
        return added;
    }

    // override 주소(수집 때 원형 노드와 추가 노드 — 원형에서 사라진 노드를 가리키던 값도
    // 대응한다). 중첩 경로가 있는 주소는 PF6이다.
    for (const PrefabNodeAddress& address : placement->overrides.addresses) {
        if (address.instancePath.IsEmpty() && address.node != Guid{} &&
            !nodes.TryPushBack(address.node)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    algo::Sort(nodes.View(), &GuidLess);
    if (!out.TryReserve(out.Size() + nodes.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    const Guid old = placement->instanceGuid;
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (index != 0 && nodes[index - 1] == nodes[index]) {
            continue;
        }

        (void)out.TryPushBack(EntityRemap{DerivePrefabEntityId(old, nodes[index]),
                                          DerivePrefabEntityId(fresh, nodes[index])});
    }

    return Result<void>::Success();
}

// 단위 끝이 SoftEntityId::entity인 wire Guid 값(16 byte)을 table로 고친다.
Result<void> RewriteLeafGuid(Allocator& scratch, Array<uint8>& payload,
                             Span<const EntityRemap>& table) noexcept {
    auto reader = ArchiveReader::Create(payload.View());
    if (!reader) {
        return Result<void>::Failure(reader.Error());
    }

    auto value = reader.Value().ReadGuid();
    if (!value) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    auto mapped = MapEntity(value.Value(), &table);
    if (!mapped) {
        return Result<void>::Failure(mapped.Error());
    }

    if (mapped.Value() == value.Value()) {
        return Result<void>::Success();
    }

    ArchiveWriter writer(scratch);
    if (auto written = writer.WriteGuid(mapped.Value()); !written) {
        return written;
    }

    const Span<const uint8> bytes = writer.View();
    if (bytes.Size() != payload.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    for (usize index = 0; index < bytes.Size(); ++index) {
        payload[index] = bytes[index];
    }

    return Result<void>::Success();
}

Result<void> Apply(Allocator& scratch, InstancedStruct<>& element, Guid fresh,
                   Span<const EntityRemap> table) noexcept {
    PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    const TypeId softEntity = GeneratedType<SoftEntityId>::Id();
    const Guid entityField = EntityFieldId();
    if (entityField == Guid{}) {
        Log::Error(
            LogPrefabPlacementRemap,
            "SoftEntityId has no 'entity' member in its schema; placement overrides cannot be "
            "remapped");
        return Result<void>::Failure(ErrorCode::NotFound);
    }

    placement->instanceGuid = fresh;
    PrefabOverrideSet& overrides = placement->overrides;
    for (PrefabValueOverride& value : overrides.values) {
        const bool leaf = !value.path.IsEmpty() &&
                          value.path[value.path.Size() - 1] == entityField &&
                          value.wireType == static_cast<uint32>(WireType::Guid);
        if (leaf) {
            if (auto rewritten = RewriteLeafGuid(scratch, value.payload, table); !rewritten) {
                return rewritten;
            }

            continue;
        }

        auto rewritten = RewriteWireValueGuids(
            scratch, value.wireType, Span<uint8>(value.payload.Data(), value.payload.Size()),
            softEntity, entityField, &MapEntity, &table);
        if (!rewritten) {
            return Result<void>::Failure(rewritten.Error());
        }
    }

    for (PrefabKeyOverride& key : overrides.keys) {
        if (key.value.IsEmpty()) {
            continue;
        }

        auto rewritten = RewriteWireValueGuids(scratch, key.valueWireType,
                                               Span<uint8>(key.value.Data(), key.value.Size()),
                                               softEntity, entityField, &MapEntity, &table);
        if (!rewritten) {
            return Result<void>::Failure(rewritten.Error());
        }
    }

    for (PrefabAddedNode& added : overrides.added) {
        if (added.record.IsEmpty()) {
            continue;
        }

        auto rewritten =
            RewriteRecordGuids(scratch, Span<uint8>(added.record.Data(), added.record.Size()),
                               softEntity, entityField, &MapEntity, &table);
        if (!rewritten) {
            return Result<void>::Failure(rewritten.Error());
        }
    }

    return Result<void>::Success();
}

constexpr EntityRemapPlacementHook PlacementRemapHook{&Instance, &Derive, &Apply};

} // namespace prefab_placement_remap

const EntityRemapPlacementHook& PrefabPlacementRemapHook() noexcept {
    return prefab_placement_remap::PlacementRemapHook;
}

Result<AssetTypeHookRegistration> RegisterPrefabPlacementRemap(AssetTypeHookTable& table) noexcept {
    return RegisterLevelPlacementRemap(table, GeneratedType<PrefabPlacement>::Id(),
                                       prefab_placement_remap::PlacementRemapHook);
}

} // namespace rocks
