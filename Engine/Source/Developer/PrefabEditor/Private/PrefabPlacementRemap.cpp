#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabPlacementRemap.h>
#include "PrefabOverrideEntityRemap.h"
#include "PrefabPlacementEntities.h"

// 레벨 복제의 프리팹 배치 다시 매기기 hook이다(Docs/Design/Prefab/11-Pf5Placement.ko.md 14.9절).
namespace rocks {

namespace prefab_placement_remap {

constexpr LogCategory LogPrefabPlacementRemap{"Prefab"};

Result<Guid> Instance(const InstancedStruct<>& element) noexcept {
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<Guid>::Failure(ErrorCode::TypeMismatch);
    }

    return Result<Guid>::Success(placement->instanceGuid);
}

// 구성 걷기의 일 하나다: prefab을 Entity 접두 prefix 아래에 둔다(중첩 배치 틀 — 없으면 [N]을
// 이은 값, Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O3). depth는 주소 깊이, baseDepth는
// 그 층의 기준 사슬 길이다(Docs/Design/Prefab 15.27절).
struct RemapWalkItem {
    explicit RemapWalkItem(Allocator& allocator) noexcept : prefix(allocator) {
    }

    AssetId prefab{};
    Array<Guid> prefix;
    uint32 depth = 0;
    uint32 baseDepth = 0;
};

// 펼친 노드 주소 Entity 상위 집합의 상한이다(펼침은 부분 그래프로 나뉘어도 합이
// MaxPrefabInstanceNodes를 넘을 수 없다 — 넘으면 그 배치는 펼쳐지지 않으므로 더 걷지 않는다,
// Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E2).
constexpr usize MaxRemapEntities = usize{MaxPrefabInstanceNodes} * 2;
// 걷기가 꺼내는 일 수의 상한이다(펼침은 중첩 인스턴스도 노드 한도 안이라 이만큼이면 넉넉하다).
constexpr usize MaxRemapSteps = MaxRemapEntities;

// 걷기 상태다(쌓인 일·주소 Entity 결과).
struct RemapWalk {
    explicit RemapWalk(Allocator& allocator, const PrefabPlacement& owner, Array<Guid>& result)
        : stack(allocator), placement(owner), out(result) {
    }

    // prefab을 prefix ++ extra(중첩 배치 Entity 틀) 아래 일로 쌓는다.
    Result<void> Push(AssetId prefab, Span<const Guid> prefix, Span<const Guid> extra, uint32 depth,
                      uint32 baseDepth) noexcept {
        RemapWalkItem item(stack.GetAllocator());
        item.prefab = prefab;
        item.depth = depth;
        item.baseDepth = baseDepth;
        if (!item.prefix.TryAppend(prefix) || !item.prefix.TryAppend(extra) ||
            !stack.TryPushBack(Move(item))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    // prefix 아래 주소(경로 + NodeGuid)의 Entity를 더한다(집합 주소 경로 안쪽의 틀은 모른다 —
    // 있는 노드는 구성 걷기가 정확한 값으로 더하고, 이 값은 사라진 노드를 위한 상위 집합이다).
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
    Result<void> AddSet(const PrefabOverrideSet& set, Span<const Guid> prefix,
                        uint32 depth) noexcept {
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

            if (auto pushed = Push(set.added[index].prefab.asset, prefix,
                                   Span<const Guid>(&set.addresses[at].node, 1), depth + 1, 0);
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    Array<RemapWalkItem> stack;
    const PrefabPlacement& placement;
    Array<Guid>& out;
    // 참이면 못 읽은 가지·한도 초과를 Warning 대신 Error와 실패로 끝낸다(prefab 복제 — 구성 대상은
    // 모두 열린 Hard 의존이라 못 읽으면 불변식 위반이다, Docs/Design/Prefab/26-Pf7fDuplicate.ko.md
    // 16.34.2절 D3).
    bool strict = false;
};

// 걷기 일 하나(item)의 PrefabAsset을 읽어 그 층의 주소 Entity를 더하고 자식 일을 쌓는다(variant면
// 기준을 같은 접두로, 아니면 본문 Object 노드와 nested마다 접두 + [N]). 원형이 없으면 Warning 뒤
// 성공(더하지 않는다). 배치 prefab 자신(뿌리 일)의 조회 오류는 실패이고, 기준·중첩 가지의 조회
// 오류는 그 가지만 Warning 뒤 건너뛴다(15.27절 — 해석의 PrefabMissingNested와 같은 범위).
Result<void> AddPrefabStep(const EntityRemapAssets* assets, const RemapWalkItem& item,
                           RemapWalk& walk) noexcept {
    const PrefabPlacement& placement = walk.placement;
    const AssetId prefab = item.prefab;
    const bool root = item.depth == 0 && item.baseDepth == 0;
    // 가지 일의 조회 오류는 Warning 뒤 건너뛴다(뿌리 일이면 error를 그대로 돌려준다).
    auto branchFailure = [&](ErrorCode error) noexcept -> Result<void> {
        if (root) {
            return Result<void>::Failure(error);
        }

        if (walk.strict) {
            Log::Error(LogPrefabPlacementRemap,
                       "Prefab {Nested} nested in prefab {Prefab} of placement "
                       "{InstanceHigh}:{InstanceLow} could not be read ({Error}); its expanded "
                       "entity ids cannot be renumbered",
                       prefab.value, placement.prefab.asset.value, placement.instanceGuid.high,
                       placement.instanceGuid.low, ErrorCodeName(error));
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

    if (missing != nullptr && walk.strict) {
        Log::Error(LogPrefabPlacementRemap,
                   "Prefab {Prefab} of placement {InstanceHigh}:{InstanceLow} cannot be read "
                   "({Reason}); its expanded entity ids cannot be renumbered",
                   prefab.value, placement.instanceGuid.high, placement.instanceGuid.low, missing);
        return Result<void>::Failure(ErrorCode::NotFound);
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
        if (auto pushed = walk.Push(read.base.asset, prefix, {}, item.depth, item.baseDepth + 1);
            !pushed) {
            return pushed;
        }

        return walk.AddSet(read.overrides, prefix, item.depth);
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
        // 중첩 배치의 Entity 틀이다(비면 [N]).
        const Span<const Guid> frame = nested.entityFrame.IsEmpty()
                                           ? Span<const Guid>(&nested.instanceGuid, 1)
                                           : nested.entityFrame.View();
        if (auto pushed = walk.Push(nested.prefab.asset, prefix, frame, item.depth + 1, 0);
            !pushed) {
            return pushed;
        }

        Array<Guid> inner(walk.out.GetAllocator());
        if (!inner.TryAppend(prefix) || !inner.TryAppend(frame)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto added = walk.AddSet(nested.overrides, inner.View(), item.depth + 1); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 배치 prefab의 구성을 걸어 펼친 노드 주소 Entity 상위 집합을 out에 더한다(15.27절 — 원형을
// 해석하지 않는다: hook은 열린 패키지 찾기만 받는다). 배치 자기 overrides 주소도 더한다. 중첩 깊이·
// 기준 사슬 한도를 넘는 가지(순환 포함)와 상한을 넘는 걷기는 Warning 뒤 그만 걷는다.
Result<void> AddExpandedEntities(const EntityRemapAssets* assets, const PrefabPlacement& placement,
                                 Array<Guid>& out, bool strict = false) noexcept {
    RemapWalk walk(out.GetAllocator(), placement, out);
    walk.strict = strict;
    if (auto set = walk.AddSet(placement.overrides, Span<const Guid>(), 0); !set) {
        return set;
    }

    if (auto pushed = walk.Push(placement.prefab.asset, Span<const Guid>(), {}, 0, 0); !pushed) {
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
        if (exhausted || item.depth > MaxPrefabNestingDepth ||
            item.prefix.Size() > MaxPrefabEntityPathDepth || item.baseDepth > MaxPrefabBaseDepth) {
            if (strict) {
                Log::Error(LogPrefabPlacementRemap,
                           "Prefab {Prefab} of placement {InstanceHigh}:{InstanceLow} nests "
                           "prefabs deeper or wider than a prefab can expand (or in a cycle) under "
                           "prefab {Nested}; its expanded entity ids cannot be renumbered",
                           placement.prefab.asset.value, placement.instanceGuid.high,
                           placement.instanceGuid.low, item.prefab.value);
                return Result<void>::Failure(ErrorCode::CapacityExceeded);
            }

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

    // 옛 Entity는 옛 틀로, 새 Entity는 새 instanceGuid(틀 없음)로 계산한다(복제본은 틀을 비운다 —
    // Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O4).
    const Guid old = placement->instanceGuid;
    const Span<const Guid> frame = placement->entityFrame.View();
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (index != 0 && nodes[index - 1] == nodes[index]) {
            continue;
        }

        (void)out.TryPushBack(EntityRemap{PrefabInstanceEntity(old, frame, nodes[index]),
                                          DerivePrefabEntityId(fresh, nodes[index])});
    }

    return Result<void>::Success();
}

// payload Soft 다시 쓰기 콜백이다(user는 EntityRemapAssets 사본 — softAsset(user, asset)로 잇는다).
AssetId CallPlacementSoftAsset(AssetId asset, void* user) noexcept {
    const auto* assets = static_cast<const EntityRemapAssets*>(user);
    return assets->softAsset(assets->user, asset);
}

Result<void> Apply(Allocator& scratch, const EntityRemapAssets* assets, InstancedStruct<>& element,
                   Guid fresh, Span<const EntityRemap> table) noexcept {
    PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    placement->instanceGuid = fresh;
    placement->entityFrame.Clear();
    if (auto remapped = prefab_editor_detail::RemapPrefabOverrideSetEntities(
            scratch, placement->overrides, table);
        !remapped) {
        return remapped;
    }

    // 복제면 payload 안 Soft 값도 사본 id로 고친다(16.39.2절 G5).
    if (assets == nullptr || assets->softAsset == nullptr) {
        return Result<void>::Success();
    }

    EntityRemapAssets call = *assets;
    auto rewritten = RewritePrefabOverrideSoftValues(scratch, placement->overrides,
                                                     &CallPlacementSoftAsset, &call);
    return rewritten ? Result<void>::Success() : Result<void>::Failure(rewritten.Error());
}

constexpr EntityRemapPlacementHook PlacementRemapHook{&Instance, &Derive, &Apply};

} // namespace prefab_placement_remap

namespace prefab_editor_detail {

Result<void> AddPrefabPlacementEntities(const EntityRemapAssets* assets,
                                        const PrefabPlacement& placement,
                                        Array<Guid>& out) noexcept {
    return prefab_placement_remap::AddExpandedEntities(assets, placement, out, true);
}

} // namespace prefab_editor_detail

const EntityRemapPlacementHook& PrefabPlacementRemapHook() noexcept {
    return prefab_placement_remap::PlacementRemapHook;
}

Result<AssetTypeHookRegistration> RegisterPrefabPlacementRemap(AssetTypeHookTable& table) noexcept {
    return RegisterLevelPlacementRemap(table, GeneratedType<PrefabPlacement>::Id(),
                                       prefab_placement_remap::PlacementRemapHook);
}

} // namespace rocks
