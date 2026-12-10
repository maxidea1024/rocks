#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLimits.h>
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

// 구성 걷기의 일 하나다: prefab을 접두 경로 prefix 아래에 둔다(baseDepth는 그 층의 기준 사슬
// 길이 — Docs/Design/Prefab 15.27절).
struct RemapWalkItem {
    explicit RemapWalkItem(Allocator& allocator) noexcept : prefix(allocator) {
    }

    AssetId prefab{};
    Array<Guid> prefix;
    uint32 baseDepth = 0;
};

// 펼친 노드 주소 Entity 상위 집합의 상한이다(펼침은 MaxPrefabNodes를 넘을 수 없다 — 넘으면 그
// 배치는 펼쳐지지 않으므로 더 걷지 않는다).
constexpr usize MaxRemapEntities = usize{MaxPrefabNodes} * 2;
// 걷기가 꺼내는 일 수의 상한이다(펼침은 중첩 인스턴스도 노드 한도 안이라 이만큼이면 넉넉하다).
constexpr usize MaxRemapSteps = MaxRemapEntities;

// 걷기 상태다(쌓인 일·주소 Entity 결과).
struct RemapWalk {
    explicit RemapWalk(Allocator& allocator, const PrefabPlacement& owner, Array<Guid>& result)
        : stack(allocator), placement(owner), out(result) {
    }

    // prefab을 prefix(+ extra) 아래 일로 쌓는다.
    Result<void> Push(AssetId prefab, Span<const Guid> prefix, const Guid* extra,
                      uint32 baseDepth) noexcept {
        RemapWalkItem item(stack.GetAllocator());
        item.prefab = prefab;
        item.baseDepth = baseDepth;
        if (!item.prefix.TryAppend(prefix) ||
            (extra != nullptr && !item.prefix.TryPushBack(*extra)) ||
            !stack.TryPushBack(Move(item))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    // prefix 아래 주소(경로 + NodeGuid)의 Entity를 더한다.
    Result<void> AddAddress(Span<const Guid> prefix, Span<const Guid> path,
                            const Guid& node) noexcept {
        if (node == Guid{}) {
            return Result<void>::Success();
        }

        Array<Guid> full(out.GetAllocator());
        if (!full.TryAppend(prefix) || !full.TryAppend(path) ||
            !out.TryPushBack(DerivePrefabAddressEntity(full.View(), node))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    // override 집합(prefix 아래 층의 것)의 주소를 더하고 추가 중첩 인스턴스를 쌓는다. 지운 노드·
    // 원형에서 사라진 노드를 가리키던 주소도 더한다(대응은 값이 같을 때만 쓰인다).
    Result<void> AddSet(const PrefabOverrideSet& set, Span<const Guid> prefix) noexcept {
        for (const PrefabNodeAddress& address : set.addresses) {
            if (auto added = AddAddress(prefix, address.instancePath.View(), address.node);
                !added) {
                return added;
            }
        }

        for (usize index = 0; index < set.added.Size(); ++index) {
            const usize at = usize{set.archetypeNodes} + index;
            if (set.added[index].kind != PrefabAddedNodeKind::NestedInstance ||
                at >= set.addresses.Size()) {
                continue;
            }

            if (auto pushed =
                    Push(set.added[index].prefab.asset, prefix, &set.addresses[at].node, 0);
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Array<RemapWalkItem> stack;
    const PrefabPlacement& placement;
    Array<Guid>& out;
};

// 걷기 일 하나(item)의 PrefabAsset을 읽어 그 층의 주소 Entity를 더하고 자식 일을 쌓는다(variant면
// 기준을 같은 접두로, 아니면 본문 Object 노드와 nested마다 접두 + [N]). 원형이 없으면 Warning 뒤
// 성공(더하지 않는다). 배치 prefab 자신(뿌리 일)의 조회 오류는 실패이고, 기준·중첩 가지의 조회
// 오류는 그 가지만 Warning 뒤 건너뛴다(15.27절 — 해석의 PrefabMissingNested와 같은 범위).
Result<void> AddPrefabStep(const EntityRemapAssets* assets, const RemapWalkItem& item,
                           RemapWalk& walk) noexcept {
    const PrefabPlacement& placement = walk.placement;
    const AssetId prefab = item.prefab;
    const bool root = item.prefix.IsEmpty() && item.baseDepth == 0;
    // 가지 일의 조회 오류는 Warning 뒤 건너뛴다(뿌리 일이면 error를 그대로 돌려준다).
    auto branchFailure = [&](ErrorCode error) noexcept -> Result<void> {
        if (root) {
            return Result<void>::Failure(error);
        }

        Log::Warning(LogPrefabPlacementRemap,
                     "Prefab {Nested} nested in prefab {Prefab} of placement "
                     "{InstanceHigh}:{InstanceLow} could not be read ({Error}); entity references "
                     "to its expanded actors keep the original ids (PrefabPlacementRemapNoPrefab)",
                     prefab.value, placement.prefab.asset.value, placement.instanceGuid.high,
                     placement.instanceGuid.low, ErrorCodeName(error));
        return Result<void>::Success();
    };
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
        if (!root) {
            return branchFailure(found.Error());
        }

        Log::Error(LogPrefabPlacementRemap,
                   "Prefab {Prefab} of placement {InstanceHigh}:{InstanceLow} lookup failed: "
                   "{Error}",
                   prefab.value, placement.instanceGuid.high, placement.instanceGuid.low,
                   ErrorCodeName(found.Error()));
        return Result<void>::Failure(found.Error());
    }

    // 찾기가 성공했는데 null handle이면 assets 계약 위반이다(없으면 NotFound여야 한다).
    if (found.Value().IsNull()) {
        if (!root) {
            return branchFailure(ErrorCode::InvalidArgument);
        }

        Log::Error(LogPrefabPlacementRemap,
                   "Asset lookup for prefab {Prefab} returned a null object; it must return "
                   "NotFound when the prefab is not open",
                   prefab.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto asset = assets->registry->Resolve<PrefabAsset>(*assets->access, found.Value());
    if (!asset) {
        if (!root) {
            return branchFailure(asset.Error());
        }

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
        return root ? Result<void>::Failure(pointer.Error()) : branchFailure(pointer.Error());
    }

    const PrefabAsset& read = *pointer.Value();
    const Span<const Guid> prefix = item.prefix.View();
    if (!read.base.IsNull()) {
        if (auto pushed = walk.Push(read.base.asset, prefix, nullptr, item.baseDepth + 1);
            !pushed) {
            return pushed;
        }

        return walk.AddSet(read.overrides, prefix);
    }

    for (const PrefabNodeInfo& info : read.nodeInfo) {
        if (info.kind != PrefabNodeKind::Object) {
            continue;
        }

        if (auto added = walk.AddAddress(prefix, Span<const Guid>(), info.node); !added) {
            return added;
        }
    }

    for (const PrefabPlacement& nested : read.nested) {
        if (auto pushed = walk.Push(nested.prefab.asset, prefix, &nested.instanceGuid, 0);
            !pushed) {
            return pushed;
        }

        Array<Guid> inner(walk.out.GetAllocator());
        if (!inner.TryAppend(prefix) || !inner.TryPushBack(nested.instanceGuid)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto added = walk.AddSet(nested.overrides, inner.View()); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 배치 prefab의 구성을 걸어 펼친 노드 주소 Entity 상위 집합을 out에 더한다(15.27절 — 원형을
// 해석하지 않는다: hook은 열린 패키지 찾기만 받는다). 배치 자기 overrides 주소도 더한다. 중첩 깊이·
// 기준 사슬 한도를 넘는 가지(순환 포함)와 상한을 넘는 걷기는 Warning 뒤 그만 걷는다.
Result<void> AddExpandedEntities(const EntityRemapAssets* assets, const PrefabPlacement& placement,
                                 Array<Guid>& out) noexcept {
    RemapWalk walk(out.GetAllocator(), placement, out);
    if (auto set = walk.AddSet(placement.overrides, Span<const Guid>()); !set) {
        return set;
    }

    if (auto pushed = walk.Push(placement.prefab.asset, Span<const Guid>(), nullptr, 0); !pushed) {
        return pushed;
    }

    // 꺼낸 일 수다(본문 없는 prefab의 분기 순환은 out을 늘리지 않으므로 일 수로도 멈춘다).
    usize steps = 0;
    // 한도 Warning은 배치마다 한 번이다(분기 순환이 경계마다 남기지 않게).
    bool warned = false;
    while (!walk.stack.IsEmpty()) {
        auto popped = walk.stack.TryPopBack();
        if (!popped) {
            return Result<void>::Failure(popped.Error());
        }

        const RemapWalkItem item = Move(popped.Value());
        const bool exhausted = out.Size() > MaxRemapEntities || ++steps > MaxRemapSteps;
        if (exhausted || item.prefix.Size() > MaxPrefabNestingDepth ||
            item.baseDepth > MaxPrefabBaseDepth) {
            if (!warned) {
                Log::Warning(LogPrefabPlacementRemap,
                             "Prefab {Prefab} of placement {InstanceHigh}:{InstanceLow} nests "
                             "prefabs deeper or wider than a prefab can expand (or in a cycle); "
                             "entity references under prefab {Nested} keep the original ids "
                             "(PrefabPlacementRemapNoPrefab)",
                             placement.prefab.asset.value, placement.instanceGuid.high,
                             placement.instanceGuid.low, item.prefab.value);
                warned = true;
            }

            if (exhausted) {
                break;
            }

            continue;
        }

        if (auto stepped = AddPrefabStep(assets, item, walk); !stepped) {
            return stepped;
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

    // 펼친 노드 주소 Entity 상위 집합(구성 걷기)과 배치 override 주소(원형에서 사라진 노드를
    // 가리키던 값도 대응한다)다.
    Array<Guid> nodes(out.GetAllocator());
    if (auto added = AddExpandedEntities(assets, *placement, nodes); !added) {
        return added;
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
