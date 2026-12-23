#include <AssetRuntime/AssetDuplicateGroup.h>
#include <Core/Algorithms.h>
#include <Core/Diagnostics/Log.h>
#include <LevelAssetsEditor/LevelAssetsEditor.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabDuplicateRecord.h>
#include <PrefabEditor/PrefabPlacementRemap.h>
#include <World/LevelTransform.h>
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
// 그 층의 기준 사슬 길이다(Docs/Design/Prefab 15.27절). copied는 이 층을 가리키는 참조가 사본 안에
// 있는지다(복사 표지 — 31-GroupDuplicate.ko.md 16.39.2절 G7).
struct RemapWalkItem {
    explicit RemapWalkItem(Allocator& allocator) noexcept : prefix(allocator) {
    }

    AssetId prefab{};
    Array<Guid> prefix;
    uint32 depth = 0;
    uint32 baseDepth = 0;
    bool copied = false;
};

// prefab이 묶음 원본인지다(묶음이 없으면 거짓).
bool InDuplicateGroup(const AssetDuplicateGroup* group, AssetId prefab) noexcept {
    return group != nullptr && !group->CopyOf(prefab).IsNull();
}

// 펼친 노드 주소 Entity 상위 집합의 상한이다(펼침은 부분 그래프로 나뉘어도 합이
// MaxPrefabInstanceNodes를 넘을 수 없다 — 넘으면 그 배치는 펼쳐지지 않으므로 더 걷지 않는다,
// Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E2).
constexpr usize MaxRemapEntities = usize{MaxPrefabInstanceNodes} * 2;
// 걷기가 꺼내는 일 수의 상한이다(펼침은 중첩 인스턴스도 노드 한도 안이라 이만큼이면 넉넉하다).
constexpr usize MaxRemapSteps = MaxRemapEntities;

// 걷기 상태다(쌓인 일·지역 Entity 쌍 결과).
struct RemapWalk {
    explicit RemapWalk(Allocator& allocator, const PrefabPlacement& owner,
                       Array<EntityRemap>& result)
        : stack(allocator), placement(owner), out(result) {
    }

    // prefab을 prefix ++ extra(중첩 배치 Entity 틀) 아래 일로 쌓는다.
    Result<void> Push(AssetId prefab, Span<const Guid> prefix, Span<const Guid> extra, uint32 depth,
                      uint32 baseDepth, bool copied) noexcept {
        RemapWalkItem item(stack.GetAllocator());
        item.prefab = prefab;
        item.depth = depth;
        item.baseDepth = baseDepth;
        item.copied = copied;
        if (!item.prefix.TryAppend(prefix) || !item.prefix.TryAppend(extra) ||
            !stack.TryPushBack(Move(item))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    // prefix 아래 주소(경로 + NodeGuid)의 Entity를 v → v로 더한다(집합 주소 경로 안쪽의 틀은
    // 모른다 — 있는 노드는 구성 걷기가 정확한 값으로 더하고, 이 값은 사라진 노드를 위한 상위
    // 집합이다).
    Result<void> AddAddress(Span<const Guid> prefix, Span<const Guid> path,
                            const Guid& node) noexcept {
        if (node == Guid{}) {
            return Result<void>::Success();
        }

        Array<Guid> full(out.GetAllocator());
        if (!full.TryAppend(prefix) || !full.TryAppend(path)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        const Guid entity = DerivePrefabAddressEntity(full.View(), node);
        if (!out.TryPushBack(EntityRemap{entity, entity})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    // override 집합(prefix 아래 층의 것)의 주소를 더하고 추가 중첩 인스턴스를 쌓는다. 지운 노드·
    // 원형에서 사라진 노드를 가리키던 주소도 더한다(대응은 값이 같을 때만 쓰인다). copied는 그
    // 집합이 사본 안에 있는지다(추가 중첩 참조의 복사 표지).
    Result<void> AddSet(const PrefabOverrideSet& set, Span<const Guid> prefix, uint32 depth,
                        bool copied) noexcept {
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
                    Push(set.added[index].prefab.asset, prefix,
                         Span<const Guid>(&set.addresses[at].node, 1), depth + 1, 0, copied);
                !pushed) {
                return pushed;
            }
        }

        return Result<void>::Success();
    }

    // 묶음 prefab 층(사본 안 참조, variant 아님)을 기록 entities로 더한다(16.39.2절 G7 — 기록이 그
    // 층의 본문 Actor·중첩 펼친 값·집합 주소를 이미 담는다). Derive는 접기라 Derive(prefix, e)가
    // 걷기 값과 같다. 오류: 기록 오류(Error 로그), 할당 실패.
    Result<void> AddRecord(AssetId prefab, Span<const Guid> prefix) noexcept {
        auto found = group->Record(prefab, PrefabDuplicateRecordKind);
        if (!found) {
            Log::Error(LogPrefabPlacementRemap,
                       "Prefab {Prefab} nested under placement {InstanceHigh}:{InstanceLow} has no "
                       "group duplicate record ({Error}); its expanded entity ids cannot follow "
                       "the copy",
                       prefab.value, placement.instanceGuid.high, placement.instanceGuid.low,
                       ErrorCodeName(found.Error()));
            return Result<void>::Failure(found.Error());
        }

        const auto& record = static_cast<const PrefabDuplicateRecord&>(*found.Value());
        if (!out.TryReserve(out.Size() + record.entities.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const EntityRemap& pair : record.entities) {
            (void)out.TryPushBack(EntityRemap{DerivePrefabAddressEntity(prefix, pair.from),
                                              DerivePrefabAddressEntity(prefix, pair.to)});
        }

        return Result<void>::Success();
    }

    Array<RemapWalkItem> stack;
    const PrefabPlacement& placement;
    Array<EntityRemap>& out;
    // 묶음 복제 문맥이다(null이면 모든 쌍이 v → v).
    AssetDuplicateGroup* group = nullptr;
    // 참이면 못 읽은 가지·한도 초과를 Warning 대신 Error와 실패로 끝낸다(prefab 복제 — 구성 대상은
    // 모두 열린 Hard 의존이라 못 읽으면 불변식 위반이다, Docs/Design/Prefab/26-Pf7fDuplicate.ko.md
    // 16.34.2절 D3).
    bool strict = false;
};

// 걷기 일 하나(item)의 PrefabAsset을 읽어 그 층의 주소 Entity를 더하고 자식 일을 쌓는다(variant면
// 기준을 같은 접두로, 아니면 본문 Object 노드와 nested마다 접두 + [N]). 원형이 없으면 Warning 뒤
// 성공(더하지 않는다). 배치 prefab 자신(뿌리 일)의 조회 오류는 실패이고, 기준·중첩 가지의 조회
// 오류는 그 가지만 Warning 뒤 건너뛴다(15.27절 — 해석의 PrefabMissingNested와 같은 범위). 사본 안
// 묶음 prefab 층이면 더하지 않고 recorded를 참으로 준다 — 기록은 자기 임시 Registry를 열므로 부르는
// 쪽이 여기서 연 scope 밖에서 더한다.
Result<void> AddPrefabStep(const EntityRemapAssets* assets, const RemapWalkItem& item,
                           RemapWalk& walk, bool& recorded) noexcept {
    recorded = false;
    const PrefabPlacement& placement = walk.placement;
    const AssetId prefab = item.prefab;
    const bool root = item.depth == 0 && item.baseDepth == 0;
    // 사본 안 묶음 prefab 층은 G2가 열어 두므로 못 읽으면 불변식 위반이다(16.39.2절 G9 PA1f3c1 —
    // Warning 대신 Error와 실패).
    const bool strict = walk.strict || (item.copied && InDuplicateGroup(walk.group, prefab));
    // 가지 일의 조회 오류는 Warning 뒤 건너뛴다(뿌리 일이면 error를 그대로 돌려준다).
    auto branchFailure = [&](ErrorCode error) noexcept -> Result<void> {
        if (root) {
            return Result<void>::Failure(error);
        }

        if (strict) {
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

    if (missing != nullptr && strict) {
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

    // 원형은 assets의 Registry에 있다. 다시 매기는 본문의 임시 Registry scope 안에서 불러도(레벨
    // 굽기) 그 문맥으로 읽는다.
    ObjectAccessScope scope(*assets->access);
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
    // 이 층이 사본(X')이면 그 안의 참조도 사본 안이다(복사 표지 — 16.39.2절 G7).
    const bool copiedLayer = item.copied && InDuplicateGroup(walk.group, prefab);
    if (!read.base.IsNull()) {
        if (auto pushed =
                walk.Push(read.base.asset, prefix, {}, item.depth, item.baseDepth + 1, copiedLayer);
            !pushed) {
            return pushed;
        }

        return walk.AddSet(read.overrides, prefix, item.depth, copiedLayer);
    }

    // 사본 안 묶음 prefab 층은 기록이 덮는다(그 아래로 걷지 않는다).
    if (copiedLayer) {
        recorded = true;
        return Result<void>::Success();
    }

    for (const PrefabNodeInfo& info : read.nodeInfo) {
        if (info.kind != PrefabNodeKind::Object) {
            continue;
        }

        if (auto added = walk.AddAddress(prefix, Span<const Guid>(), info.node); !added) {
            return added;
        }
    }

    // 원본 그대로 남는 층 안의 참조는 원본을 가리킨다(복사 표지 거짓).
    for (const PrefabPlacement& nested : read.nested) {
        // 중첩 배치의 Entity 틀이다(비면 [N]).
        const Span<const Guid> frame = nested.entityFrame.IsEmpty()
                                           ? Span<const Guid>(&nested.instanceGuid, 1)
                                           : nested.entityFrame.View();
        if (auto pushed = walk.Push(nested.prefab.asset, prefix, frame, item.depth + 1, 0, false);
            !pushed) {
            return pushed;
        }

        Array<Guid> inner(walk.out.GetAllocator());
        if (!inner.TryAppend(prefix) || !inner.TryAppend(frame)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        if (auto added = walk.AddSet(nested.overrides, inner.View(), item.depth + 1, false);
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 배치 prefab의 구성을 걸어 펼친 노드 지역 Entity 쌍을 out에 더한다(15.27절 — 원형을 해석하지
// 않는다: hook은 열린 패키지 찾기만 받는다). 배치 자기 overrides 주소도 더한다. 배치는 사본 안에
// 있다(뿌리 일과 배치 집합의 추가 중첩은 복사 표지 참). 중첩 깊이·기준 사슬 한도를 넘는 가지(순환
// 포함)와 상한을 넘는 걷기는 Warning 뒤 그만 걷는다(strict면 Error와 실패).
Result<void> AddExpandedEntities(const EntityRemapAssets* assets, AssetDuplicateGroup* group,
                                 const PrefabPlacement& placement, Array<EntityRemap>& out,
                                 bool strict = false) noexcept {
    RemapWalk walk(out.GetAllocator(), placement, out);
    walk.strict = strict;
    walk.group = group;
    if (auto set = walk.AddSet(placement.overrides, Span<const Guid>(), 0, true); !set) {
        return set;
    }

    if (auto pushed = walk.Push(placement.prefab.asset, Span<const Guid>(), {}, 0, 0, true);
        !pushed) {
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

        bool recorded = false;
        if (auto stepped = AddPrefabStep(assets, item, walk, recorded); !stepped) {
            return stepped;
        }

        if (recorded) {
            if (auto added = walk.AddRecord(item.prefab, item.prefix.View()); !added) {
                return added;
            }
        }
    }

    return Result<void>::Success();
}

// 묶음 복제 문맥이다(EntityRemapAssets::group — 불투명, null이면 평범한 복제).
AssetDuplicateGroup* GroupOf(const EntityRemapAssets* assets) noexcept {
    return assets != nullptr ? static_cast<AssetDuplicateGroup*>(assets->group) : nullptr;
}

// 배치 걷기의 prefab 찾기다(16.39.2절 G9 PA1f3c1 리뷰): 레벨 찾기(레벨 Hard 의존 — 배치 prefab·
// 집합 추가 중첩만 담고 그 기준·중첩은 담지 않는다)에서 닿는 prefab의 Hard 닫힘이고, 닫힘에 없으면
// 레벨 찾기 결과다.
struct PlacementPrefabs {
    explicit PlacementPrefabs(Allocator& allocator) noexcept : closure(allocator) {
    }

    const EntityRemapAssets* level = nullptr;
    prefab_editor_detail::PrefabCopyLookup closure;
    EntityRemapAssets assets;
};

Result<ObjectHandle> FindPlacementPrefab(void* user, AssetId asset) noexcept {
    const auto& prefabs = *static_cast<const PlacementPrefabs*>(user);
    if (const ObjectHandle* found = prefabs.closure.objects.Find(asset.value); found != nullptr) {
        return Result<ObjectHandle>::Success(*found);
    }

    return prefabs.level->find(prefabs.level->user, asset);
}

// placement 걷기의 찾기를 out에 만들어 준다(assets에 찾기가 없으면 assets 그대로 — 걷기가 그
// 까닭을 Warning·Error로 남긴다). 레벨 찾기가 못 찾는 뿌리는 닫힘에서 빠진다(걷기가 같은 찾기로
// 다시 물어 그 오류를 남긴다). 만든 찾기는 Soft 값 바꾸기를 하지 않는다(softAsset null). 오류: 객체
// 접근 오류, 할당 실패.
Result<const EntityRemapAssets*> MakePlacementPrefabs(Allocator& allocator,
                                                      const EntityRemapAssets* assets,
                                                      const PrefabPlacement& placement,
                                                      PlacementPrefabs& out) noexcept {
    using Out = Result<const EntityRemapAssets*>;
    if (assets == nullptr || assets->find == nullptr || assets->registry == nullptr ||
        assets->access == nullptr) {
        return Out::Success(assets);
    }

    Array<ObjectHandle> roots(allocator);
    auto addRoot = [&](AssetId prefab) noexcept -> bool {
        if (prefab.IsNull()) {
            return true;
        }

        auto found = assets->find(assets->user, prefab);
        return !found || roots.TryPushBack(found.Value()).IsOk();
    };
    bool added = addRoot(placement.prefab.asset);
    for (const PrefabAddedNode& node : placement.overrides.added) {
        if (node.kind == PrefabAddedNodeKind::NestedInstance) {
            added = added && addRoot(node.prefab.asset);
        }
    }

    if (!added) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    // 닫힘도 원형을 읽는다(AddPrefabStep과 같은 문맥).
    ObjectAccessScope scope(*assets->access);
    if (auto collected = prefab_editor_detail::CollectPrefabCopyAssets(
            allocator, *assets->registry, *assets->access, roots.View(), out.closure);
        !collected) {
        return Out::Failure(collected.Error());
    }

    out.level = assets;
    out.assets = *assets;
    out.assets.find = &FindPlacementPrefab;
    out.assets.softAsset = nullptr;
    out.assets.user = &out;
    return Out::Success(&out.assets);
}

Result<void> Derive(const EntityRemapAssets* assets, const InstancedStruct<>& element, Guid fresh,
                    Array<EntityRemap>& out) noexcept {
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    PlacementPrefabs prefabs(out.GetAllocator());
    auto walkAssets = MakePlacementPrefabs(out.GetAllocator(), assets, *placement, prefabs);
    if (!walkAssets) {
        return Result<void>::Failure(walkAssets.Error());
    }

    // 펼친 노드 주소 Entity 상위 집합(구성 걷기)과 배치 override 주소(원형에서 사라진 노드를
    // 가리키던 값도 대응한다)다. 묶음 복제면 묶음 prefab 층이 기록 대응을 따른다(16.39.2절 G9
    // PA1f3c1 — 평범한 복제는 모든 쌍이 v → v).
    Array<EntityRemap> nodes(out.GetAllocator());
    if (auto added = AddExpandedEntities(walkAssets.Value(), GroupOf(assets), *placement, nodes);
        !added) {
        return added;
    }

    if (auto merged = prefab_editor_detail::MergePrefabEntityPairs(nodes); !merged) {
        return merged;
    }

    if (!out.TryReserve(out.Size() + nodes.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 옛 Entity는 옛 틀로, 새 Entity는 새 instanceGuid(틀 없음)로 계산한다(복제본은 틀을 비운다 —
    // Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O4).
    const Guid old = placement->instanceGuid;
    const Span<const Guid> frame = placement->entityFrame.View();
    for (const EntityRemap& node : nodes) {
        (void)out.TryPushBack(EntityRemap{PrefabInstanceEntity(old, frame, node.from),
                                          DerivePrefabEntityId(fresh, node.to)});
    }

    return Result<void>::Success();
}

bool LocalPairLess(const EntityRemap& left, const EntityRemap& right) noexcept {
    return GuidLess(left.from, right.from);
}

// 묶음 복제의 배치 자기 집합 값이다(16.39.2절 G9 PA1f3c1): 집합 안에서 배치 자신을 가리키는 값은
// 배치 지역 꼴(v — 틀 없음)이라 걷기 쌍 중 바뀐 것(v → v')을 table(레벨 꼴 대응)과 합친 표로
// 고친다(prefab 중첩 배치의 RemapPrefabCopySets와 같은 규칙). 오류: 걷기·합치기 오류, 합친 표의
// from 겹침 InvalidArgument(Error 로그 — 원본에 이미 frame 겹침이 있다), 값 바꾸기 오류, 할당 실패.
Result<void> RemapGroupPlacementValues(Allocator& scratch, const EntityRemapAssets* assets,
                                       AssetDuplicateGroup& group, PrefabPlacement& placement,
                                       Span<const EntityRemap> table) noexcept {
    Array<EntityRemap> local(scratch);
    if (auto added = AddExpandedEntities(assets, &group, placement, local); !added) {
        return added;
    }

    if (auto merged = prefab_editor_detail::MergePrefabEntityPairs(local); !merged) {
        return merged;
    }

    usize kept = 0;
    for (usize index = 0; index < local.Size(); ++index) {
        if (!(local[index].from == local[index].to)) {
            local[kept] = local[index];
            ++kept;
        }
    }

    if (kept == 0) {
        return prefab_editor_detail::RemapPrefabOverrideSetEntities(scratch, placement.overrides,
                                                                    table);
    }

    Array<EntityRemap> merged(scratch);
    if (!merged.TryReserve(table.Size() + kept) || !merged.TryAppend(table) ||
        !merged.TryAppend(Span<const EntityRemap>(local.Data(), kept))) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    algo::Sort(merged.View(), &LocalPairLess);
    for (usize at = 1; at < merged.Size(); ++at) {
        if (merged[at - 1].from == merged[at].from) {
            Log::Error(LogPrefabPlacementRemap,
                       "Placement {InstanceHigh}:{InstanceLow} has a local entity id {High}:{Low} "
                       "equal to a level entity id; the original already has overlapping entity "
                       "frames",
                       placement.instanceGuid.high, placement.instanceGuid.low,
                       merged[at].from.high, merged[at].from.low);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return prefab_editor_detail::RemapPrefabOverrideSetEntities(scratch, placement.overrides,
                                                                merged.View());
}

// 묶음 복제의 배치 baseRevision이다(16.39.2절 G9 PA1f3c1): 배치 prefab이 묶음에 있고 원본 값이
// 기록 sourceRevision(원본의 지금 키)과 같으면 사본 키로 쓴다(낡았으면 그대로 — 원형 바뀜 Warning을
// 지킨다). 오류: 기록 오류(Error 로그).
Result<void> RemapGroupPlacementBase(AssetDuplicateGroup& group,
                                     PrefabPlacement& placement) noexcept {
    const AssetId prefab = placement.prefab.asset;
    if (group.CopyOf(prefab).IsNull()) {
        return Result<void>::Success();
    }

    auto found = group.Record(prefab, PrefabDuplicateRecordKind);
    if (!found) {
        Log::Error(LogPrefabPlacementRemap,
                   "Prefab {Prefab} of placement {InstanceHigh}:{InstanceLow} has no group "
                   "duplicate record ({Error}); its base revision cannot follow the copy",
                   prefab.value, placement.instanceGuid.high, placement.instanceGuid.low,
                   ErrorCodeName(found.Error()));
        return Result<void>::Failure(found.Error());
    }

    const auto& record = static_cast<const PrefabDuplicateRecord&>(*found.Value());
    if (placement.baseRevision == record.sourceRevision) {
        placement.baseRevision = record.resolvedRevision;
    }

    return Result<void>::Success();
}

Result<void> Apply(Allocator& scratch, const EntityRemapAssets* assets, InstancedStruct<>& element,
                   Guid fresh, Span<const EntityRemap> table) noexcept {
    PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 묶음 복제면 값(옛 주소로 센 걷기 쌍) → 주소 → baseRevision 차례로 묶음 사본을
    // 따른다(16.39.2절 G9 PA1f3c1). 걷기 로그가 옛 instanceGuid를 쓰도록 새 값을 쓰기 전에 한다.
    if (AssetDuplicateGroup* group = GroupOf(assets); group != nullptr) {
        PlacementPrefabs prefabs(scratch);
        auto walkAssets = MakePlacementPrefabs(scratch, assets, *placement, prefabs);
        if (!walkAssets) {
            return Result<void>::Failure(walkAssets.Error());
        }

        if (auto values =
                RemapGroupPlacementValues(scratch, walkAssets.Value(), *group, *placement, table);
            !values) {
            return values;
        }

        if (auto moved = prefab_editor_detail::RemapGroupSetAddresses(
                *walkAssets.Value(), *group, placement->prefab.asset, placement->overrides);
            !moved) {
            return Result<void>::Failure(moved.Error());
        }

        if (auto based = RemapGroupPlacementBase(*group, *placement); !based) {
            return based;
        }
    } else if (auto remapped = prefab_editor_detail::RemapPrefabOverrideSetEntities(
                   scratch, placement->overrides, table);
               !remapped) {
        return remapped;
    }

    placement->instanceGuid = fresh;
    placement->entityFrame.Clear();

    if (assets == nullptr) {
        return Result<void>::Success();
    }

    // 복제면 payload 안 Soft 값도 사본 id로 고친다(16.39.2절 G5).
    if (assets->softAsset != nullptr) {
        auto rewritten = RewritePrefabOverrideSoftValues(scratch, placement->overrides,
                                                         assets->softAsset, assets->user);
        if (!rewritten) {
            return Result<void>::Failure(rewritten.Error());
        }
    }

    // payload 안 에셋 문구도 사본 id에서 파생한 id로 고친다(LevelPackage 4.2절 LZ5c2a2).
    if (assets->textCopy.IsNull()) {
        return Result<void>::Success();
    }

    auto texts = RewritePrefabOverrideTextIds(scratch, placement->overrides, assets->textCopy, {});
    return texts ? Result<void>::Success() : Result<void>::Failure(texts.Error());
}

// 배치 override payload의 고른 에셋 문구 id만 owner에서 파생한 값으로 바꾼다(Localization 7.3절
// LZ5c3e2b1 — 제자리 재발급, 인스턴스 Guid·Entity ID는 그대로).
Result<usize> ReissueTexts(Allocator& scratch, InstancedStruct<>& element, AssetId owner,
                           Span<const Guid> chosen) noexcept {
    PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<usize>::Failure(ErrorCode::TypeMismatch);
    }

    // 빈 목록은 RewritePrefabOverrideTextIds에서 "모두"라 제자리 재발급 계약(하나 이상)과 다르다.
    if (chosen.IsEmpty()) {
        return Result<usize>::Failure(ErrorCode::InvalidArgument);
    }

    return RewritePrefabOverrideTextIds(scratch, placement->overrides, owner, chosen);
}

// 레벨 인스턴스 굽기다(Docs/Design/WorldStreaming 3.8절 9): instanceGuid와 파생 틀은 그대로 두어
// spawn이 별도 Level로 편입했을 때와 같은 펼친 값을 내게 하고, 레벨 인스턴스 Guid를 적는다.
Result<void> Embed(Allocator& scratch, InstancedStruct<>& element, const EntityRemapEmbed& embed,
                   Span<const EntityRemap> table) noexcept {
    PrefabPlacement* placement = element.Get<PrefabPlacement>();
    if (placement == nullptr) {
        return Result<void>::Failure(ErrorCode::TypeMismatch);
    }

    // 이미 구운 배치는 저장 레벨에 없다(쿠커만 적는다).
    if (placement->levelInstanceGuid != Guid{}) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto remapped = prefab_editor_detail::RemapPrefabOverrideSetEntities(
            scratch, placement->overrides, table);
        !remapped) {
        return remapped;
    }

    placement->levelInstanceGuid = embed.levelInstance;
    placement->transform = ApplyLevelTransformTo(embed.levelTransform, placement->transform,
                                                 LevelTransformParts::All());
    return Result<void>::Success();
}

// 구운 배치의 레벨 인스턴스다.
Result<Guid> EmbeddedIn(const InstancedStruct<>& element) noexcept {
    const PrefabPlacement* placement = element.Get<PrefabPlacement>();
    return placement != nullptr ? Result<Guid>::Success(placement->levelInstanceGuid)
                                : Result<Guid>::Failure(ErrorCode::TypeMismatch);
}

constexpr EntityRemapPlacementHook PlacementRemapHook{&Instance,     &Derive, &Apply,
                                                      &ReissueTexts, &Embed,  &EmbeddedIn};

// 걷기 쌍 정렬 차례다(from, 같으면 to).
bool EntityPairLess(const EntityRemap& left, const EntityRemap& right) noexcept {
    return GuidLess(left.from, right.from) ||
           (left.from == right.from && GuidLess(left.to, right.to));
}

// path 걸음이 될 수 있는 추가 중첩 인스턴스다(추가 node Guid·그 prefab·참조의 복사 표지).
struct AddedNestedStep {
    Guid node{};
    AssetId prefab{};
    bool copied = false;
};

// set의 추가 중첩 인스턴스를 out 끝에 더한다(추가 노드 주소는 그 집합 층에 속한다 — 경로가 빈다).
Result<void> AppendAddedNestedSteps(const PrefabOverrideSet& set, bool copied,
                                    Array<AddedNestedStep>& out) noexcept {
    for (usize index = 0; index < set.added.Size(); ++index) {
        const usize at = usize{set.archetypeNodes} + index;
        if (set.added[index].kind != PrefabAddedNodeKind::NestedInstance ||
            at >= set.addresses.Size()) {
            continue;
        }

        if (!out.TryPushBack(
                AddedNestedStep{set.addresses[at].node, set.added[index].prefab.asset, copied})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// prefab의 열린 PrefabAsset을 빌려 visit을 부른다(빌림은 visit 동안만 산다). 열리지 않았거나 null
// prefab이면 visit 없이 false다. 오류: 찾기 오류(NotFound 밖)·null handle InvalidArgument·대표가
// PrefabAsset 아님 TypeMismatch·접근 오류, visit의 오류.
template <class Visit>
Result<bool> VisitLayerPrefab(const EntityRemapAssets& assets, AssetId prefab,
                              Visit&& visit) noexcept {
    if (prefab.IsNull()) {
        return Result<bool>::Success(false);
    }

    auto found = assets.find(assets.user, prefab);
    if (!found) {
        return found.Error() == ErrorCode::NotFound ? Result<bool>::Success(false)
                                                    : Result<bool>::Failure(found.Error());
    }

    if (found.Value().IsNull()) {
        return Result<bool>::Failure(ErrorCode::InvalidArgument);
    }

    auto asset = assets.registry->Resolve<PrefabAsset>(*assets.access, found.Value());
    if (!asset) {
        return Result<bool>::Failure(asset.Error());
    }

    auto pointer = asset.Value().Get();
    if (!pointer) {
        return Result<bool>::Failure(pointer.Error());
    }

    if (auto visited = visit(*pointer.Value()); !visited) {
        return Result<bool>::Failure(visited.Error());
    }

    return Result<bool>::Success(true);
}

} // namespace prefab_placement_remap

namespace prefab_editor_detail {

Result<void> AddPrefabPlacementEntities(const EntityRemapAssets* assets, AssetDuplicateGroup* group,
                                        const PrefabPlacement& placement,
                                        Array<EntityRemap>& out) noexcept {
    return prefab_placement_remap::AddExpandedEntities(assets, group, placement, out, true);
}

Result<void> MergePrefabEntityPairs(Array<EntityRemap>& pairs) noexcept {
    algo::Sort(pairs.View(), &prefab_placement_remap::EntityPairLess);
    usize kept = 0;
    for (usize index = 0; index < pairs.Size();) {
        const Guid from = pairs[index].from;
        usize end = index;
        while (end < pairs.Size() && pairs[end].from == from) {
            ++end;
        }

        // 바뀐 값(to ≠ from)이 있으면 그것을, 없으면 v → v를 쓴다.
        Guid to = from;
        bool changed = false;
        for (usize at = index; at < end; ++at) {
            if (pairs[at].to == from) {
                continue;
            }

            if (changed && !(pairs[at].to == to)) {
                Log::Error(prefab_placement_remap::LogPrefabPlacementRemap,
                           "Expanded entity {High}:{Low} maps to two different copy entities; the "
                           "composition already has overlapping entity frames",
                           from.high, from.low);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            to = pairs[at].to;
            changed = true;
        }

        pairs[kept] = EntityRemap{from, to};
        ++kept;
        index = end;
    }

    (void)pairs.TryResize(kept);
    return Result<void>::Success();
}

Result<PrefabAddressLayer> FindPrefabAddressLayer(const EntityRemapAssets& assets,
                                                  AssetDuplicateGroup* group, AssetId start,
                                                  bool copied, const PrefabOverrideSet* set,
                                                  Span<const Guid> path) noexcept {
    using Out = Result<PrefabAddressLayer>;
    if (assets.find == nullptr || assets.registry == nullptr || assets.access == nullptr) {
        Log::Error(prefab_placement_remap::LogPrefabPlacementRemap,
                   "Prefab address layer lookup for prefab {Prefab} was given no asset lookup",
                   start.value);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    if (path.Size() > MaxPrefabNestingDepth) {
        Log::Error(prefab_placement_remap::LogPrefabPlacementRemap,
                   "Prefab address under prefab {Prefab} has a path of {Steps} steps, deeper than "
                   "a prefab can nest",
                   start.value, path.Size());
        return Out::Failure(ErrorCode::CapacityExceeded);
    }

    Allocator& allocator = assets.registry->ObjectAllocator();
    // 지금 층에서 path 걸음이 될 수 있는 추가 중첩 인스턴스다.
    Array<prefab_placement_remap::AddedNestedStep> candidates(allocator);
    if (set != nullptr) {
        if (auto added = prefab_placement_remap::AppendAddedNestedSteps(*set, copied, candidates);
            !added) {
            return Out::Failure(added.Error());
        }
    }

    // 걸어 갈 경로다(접두 별칭을 만나면 그 부분을 [to]로 바꾼다 — 원 path는 그대로).
    Array<Guid> working(allocator);
    if (!working.TryAppend(path)) {
        return Out::Failure(ErrorCode::OutOfMemory);
    }

    auto notOpen = [](AssetId prefab) noexcept {
        Log::Error(prefab_placement_remap::LogPrefabPlacementRemap,
                   "Prefab {Prefab} is not open while finding an override address layer; the "
                   "composition targets are open hard dependencies",
                   prefab.value);
        return Out::Failure(ErrorCode::NotFound);
    };
    AssetId current = start;
    bool currentCopied = copied;
    for (usize step = 0;; ++step) {
        // 기준 사슬 끝(본문 있는 prefab)까지 따라간다. variant 집합의 추가 중첩도 이 층 후보다.
        AssetId terminal{};
        for (uint32 chain = 0; terminal.IsNull(); ++chain) {
            if (chain > MaxPrefabBaseDepth) {
                Log::Error(prefab_placement_remap::LogPrefabPlacementRemap,
                           "Prefab {Prefab} has a variant base chain longer than a prefab can "
                           "have (or a cycle) while finding an address layer",
                           current.value);
                return Out::Failure(ErrorCode::CapacityExceeded);
            }

            AssetId next{};
            const bool layerCopied =
                currentCopied && prefab_placement_remap::InDuplicateGroup(group, current);
            auto visited = prefab_placement_remap::VisitLayerPrefab(
                assets, current, [&](const PrefabAsset& read) noexcept -> Result<void> {
                    if (read.base.IsNull()) {
                        terminal = current;
                        return Result<void>::Success();
                    }

                    next = read.base.asset;
                    return prefab_placement_remap::AppendAddedNestedSteps(read.overrides,
                                                                          layerCopied, candidates);
                });
            if (!visited) {
                return Out::Failure(visited.Error());
            }

            if (!visited.Value()) {
                return notOpen(current);
            }

            if (terminal.IsNull()) {
                current = next;
                currentCopied = layerCopied;
            }
        }

        if (step == working.Size()) {
            return Out::Success(PrefabAddressLayer{terminal, currentCopied, true});
        }

        // 걸음 g: 본문 있는 층의 중첩 배치, 없으면 이 층 후보 추가 중첩 인스턴스, 그래도 없으면
        // 사슬 끝의 접두 별칭으로 바꾼 걸음이다(별칭마다 경로가 줄어 끝난다).
        const bool childCopied =
            currentCopied && prefab_placement_remap::InDuplicateGroup(group, terminal);
        Array<prefab_placement_remap::AddedNestedStep> following(allocator);
        AssetId child{};
        bool nextCopied = childCopied;
        for (;;) {
            const Guid stepGuid = working[step];
            const Span<const Guid> rest(working.Data() + step, working.Size() - step);
            usize aliasLength = 0;
            Guid aliasTo{};
            auto visited = prefab_placement_remap::VisitLayerPrefab(
                assets, terminal, [&](const PrefabAsset& read) noexcept -> Result<void> {
                    for (const PrefabPlacement& nested : read.nested) {
                        if (nested.instanceGuid == stepGuid) {
                            child = nested.prefab.asset;
                            return prefab_placement_remap::AppendAddedNestedSteps(
                                nested.overrides, childCopied, following);
                        }
                    }

                    for (const PrefabPathAlias& alias : read.pathAliases) {
                        const usize length = alias.from.Size();
                        if (length < 2 || length > rest.Size() || length <= aliasLength) {
                            continue;
                        }

                        bool same = true;
                        for (usize at = 0; same && at < length; ++at) {
                            same = alias.from[at] == rest[at];
                        }

                        if (same) {
                            aliasLength = length;
                            aliasTo = alias.to;
                        }
                    }

                    return Result<void>::Success();
                });
            if (!visited) {
                return Out::Failure(visited.Error());
            }

            if (!visited.Value()) {
                return notOpen(terminal);
            }

            if (!child.IsNull()) {
                break;
            }

            for (const prefab_placement_remap::AddedNestedStep& candidate : candidates) {
                if (candidate.node == stepGuid) {
                    child = candidate.prefab;
                    nextCopied = candidate.copied;
                    break;
                }
            }

            if (!child.IsNull()) {
                break;
            }

            if (aliasLength == 0) {
                return Out::Success(PrefabAddressLayer{});
            }

            // [step, step + aliasLength)를 [to]로 바꾼다(짧아지므로 앞으로 당긴다).
            working[step] = aliasTo;
            const usize tail = step + aliasLength;
            for (usize at = tail; at < working.Size(); ++at) {
                working[step + 1 + (at - tail)] = working[at];
            }

            (void)working.TryResize(working.Size() - (aliasLength - 1));
        }

        candidates = Move(following);
        current = child;
        currentCopied = nextCopied;
    }
}

// 묶음 prefab 층 노드 node의 사본 NodeGuid다(16.39.2절 G7 — 기록 nodes, 없으면 그대로). 오류: 기록
// 오류(Error 로그).
Result<Guid> MapGroupPrefabNode(AssetDuplicateGroup& group, AssetId prefab,
                                const Guid& node) noexcept {
    auto found = group.Record(prefab, PrefabDuplicateRecordKind);
    if (!found) {
        Log::Error(prefab_placement_remap::LogPrefabPlacementRemap,
                   "Prefab {Prefab} has no group duplicate record ({Error}); override addresses "
                   "into it cannot follow the copy",
                   prefab.value, ErrorCodeName(found.Error()));
        return Result<Guid>::Failure(found.Error());
    }

    const Span<const EntityRemap> nodes =
        static_cast<const PrefabDuplicateRecord&>(*found.Value()).nodes.View();
    const usize low =
        algo::LowerBound(nodes, node, [](const EntityRemap& pair, const Guid& key) noexcept {
            return GuidLess(pair.from, key);
        });
    return Result<Guid>::Success(low < nodes.Size() && nodes[low].from == node ? nodes[low].to
                                                                               : node);
}

// (path, node) 주소의 node를 그 층이 사본 안 묶음 prefab이면 사본 NodeGuid로 바꾼다(16.39.2절 G7
// 주소 node). start는 path가 시작하는 층, set은 그 층 집합(추가 중첩 걸음 — null 가능)이다.
// 바꿨으면 true다. 오류: 층 찾기·기록 오류.
Result<bool> RemapGroupAddressNode(const EntityRemapAssets& assets, AssetDuplicateGroup& group,
                                   AssetId start, const PrefabOverrideSet* set,
                                   Span<const Guid> path, Guid& node) noexcept {
    auto layer = FindPrefabAddressLayer(assets, &group, start, true, set, path);
    if (!layer) {
        return Result<bool>::Failure(layer.Error());
    }

    const PrefabAddressLayer& found = layer.Value();
    if (!found.found || !found.copied || group.CopyOf(found.prefab).IsNull()) {
        return Result<bool>::Success(false);
    }

    auto mapped = MapGroupPrefabNode(group, found.prefab, node);
    if (!mapped) {
        return Result<bool>::Failure(mapped.Error());
    }

    const bool changed = !(mapped.Value() == node);
    node = mapped.Value();
    return Result<bool>::Success(changed);
}

// set(층 start에 놓인 사본 집합)의 원형 노드 주소 node를 묶음 층 대응으로 바꾼다(16.39.2절 G7 —
// 추가 노드 행은 추가 노드 Guid라 그대로). 바꾼 주소 수를 준다. 오류: 층 찾기·기록 오류.
Result<usize> RemapGroupSetAddresses(const EntityRemapAssets& assets, AssetDuplicateGroup& group,
                                     AssetId start, PrefabOverrideSet& set) noexcept {
    usize changed = 0;
    const usize archetype = set.archetypeNodes < set.addresses.Size() ? usize{set.archetypeNodes}
                                                                      : set.addresses.Size();
    for (usize index = 0; index < archetype; ++index) {
        PrefabNodeAddress& address = set.addresses[index];
        auto moved = RemapGroupAddressNode(assets, group, start, &set, address.instancePath.View(),
                                           address.node);
        if (!moved) {
            return Result<usize>::Failure(moved.Error());
        }

        changed += moved.Value() ? 1 : 0;
    }

    return Result<usize>::Success(changed);
}

Result<ObjectHandle> FindPrefabCopyAsset(void* user, AssetId asset) noexcept {
    const auto* lookup = static_cast<const PrefabCopyLookup*>(user);
    const ObjectHandle* found = lookup->objects.Find(asset.value);
    if (found == nullptr) {
        return Result<ObjectHandle>::Failure(ErrorCode::NotFound);
    }

    return Result<ObjectHandle>::Success(*found);
}

// start(원본 assetReferences)에서 PrefabAsset의 assetReferences를 따라 닿는 열린 PrefabAsset을
// 모은다(구성 대상은 Hard 의존이라 assetReferences에 있다). 못 연 의존(null 칸)과 대표가
// PrefabAsset이 아닌 import는 건너뛴다. 오류: 객체 접근 오류, 할당 실패.
Result<void> CollectPrefabCopyAssets(Allocator& allocator, ObjectRegistry& registry,
                                     const ObjectAccessContext& access,
                                     Span<const ObjectHandle> start,
                                     PrefabCopyLookup& lookup) noexcept {
    Array<ObjectHandle> pending(allocator);
    if (!pending.TryAppend(start)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    while (!pending.IsEmpty()) {
        auto popped = pending.TryPopBack();
        if (!popped) {
            return Result<void>::Failure(popped.Error());
        }

        const ObjectHandle handle = popped.Value();
        if (handle.IsNull()) {
            continue;
        }

        auto asset = registry.Resolve<PrefabAsset>(access, handle);
        if (!asset) {
            if (asset.Error() == ErrorCode::TypeMismatch) {
                continue;
            }

            return Result<void>::Failure(asset.Error());
        }

        auto pointer = asset.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        const PrefabAsset& prefab = *pointer.Value();
        auto inserted = lookup.objects.Insert(prefab.Id().value, handle);
        if (!inserted) {
            return Result<void>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            continue;
        }

        if (!pending.TryAppend(prefab.assetReferences.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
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
