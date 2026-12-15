#include "PrefabOverrideEntityRemap.h"
#include "PrefabPlacementEntities.h"

#include <AssetRuntime/AssetDuplicateGroup.h>
#include <AssetRuntime/Package.generated.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashMap.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Core/Memory/UniquePtr.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabOverride.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabResolve.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabSpawn.h>
#include <PrefabEditor/PrefabAssetHooks.h>
#include <PrefabEditor/PrefabDuplicateRecord.h>
#include <World/EntityRemap.h>

// PrefabAsset 에셋 hook이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.4절, 복제는
// 26-Pf7fDuplicate.ko.md 16.34절).
namespace rocks {

Guid PrefabDuplicatedNodeGuid(AssetId copy, const Guid& old) noexcept {
    return DeriveGuid(PrefabDuplicatedNodeDomain, copy.value, old);
}

namespace {

constexpr LogCategory LogPrefabDuplicate{"PrefabDuplicate"};
// 복제가 본문을 해석하는 임시 Registry 문맥이다(World 장부 밖).
constexpr ContextId PrefabDuplicateRegistryContext{0x5052464455504cull, 1};
// Guid 표준 문자열 버퍼 크기다(36자 + 여유).
constexpr usize GuidTextBytes = 40;

Result<void> PrefabTags(const AssetTypeHookContext& context, AssetTagSink& sink) noexcept {
    if (auto base = context.CallBaseTags(sink); !base) {
        return base;
    }

    auto asset = context.registry.Resolve<PrefabAsset>(context.access, context.object);
    if (!asset) {
        return Result<void>::Failure(asset.Error());
    }

    auto value = asset.Value().Get();
    if (!value) {
        return Result<void>::Failure(value.Error());
    }

    const PrefabAsset& prefab = *value.Value();
    auto tag = [&](const TypeId& type) noexcept {
        char storage[GuidTextBytes];
        FixedStringBuilder text{Span<char>(storage)};
        if (auto formatted = text.TryAppendFormat("{}", type); !formatted) {
            return formatted;
        }

        return sink.Add(PrefabBodyTypeTagKey, text.View());
    };
    for (const WorldBodyType& row : prefab.bodyTypes) {
        if (auto added = tag(row.type); !added) {
            return added;
        }
    }

    // 추가 노드 타입은 펼친 본문 표에 든다(16.37.2절 C8 — 그 기본값이 바뀌면 다시 쿠킹한다).
    Array<TypeId> addedTypes(context.registry.ObjectAllocator());
    if (auto collected = AppendPrefabAddedTypes(prefab.overrides, prefab.nested.View(), addedTypes);
        !collected) {
        return collected;
    }

    for (const TypeId& type : addedTypes) {
        bool listed = false;
        for (const WorldBodyType& row : prefab.bodyTypes) {
            listed = listed || row.type == type;
        }

        if (listed) {
            continue;
        }

        if (auto added = tag(type); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

// 복제가 다시 인코딩할 때 Component 노드의 NodeGuid를 원본 nodeInfo에서 찾는다(해석한 노드 handle →
// 노드 번호 — 본문 노드 순서). Lookup은 원본 값(옛 revision 대조), LookupCopy는 사본 값(D1)이다.
struct DuplicateGuids {
    explicit DuplicateGuids(Allocator& allocator) noexcept : index(allocator) {
    }

    HashMap<ObjectHandle, uint32> index;
    Span<const PrefabNodeInfo> info;
    AssetId copy{};

    // nodes(Stage 노드 순서)의 색인을 만든다. 오류: 할당 실패.
    Result<void> Build(Span<const ObjectHandle> nodes) noexcept {
        if (!index.Reserve(nodes.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize node = 0; node < nodes.Size(); ++node) {
            if (auto inserted = index.Insert(nodes[node], static_cast<uint32>(node)); !inserted) {
                return Result<void>::Failure(inserted.Error());
            }
        }

        return Result<void>::Success();
    }

    static Result<Guid> Lookup(ObjectHandle node, void* user) noexcept {
        const auto* self = static_cast<const DuplicateGuids*>(user);
        const uint32* found = self->index.Find(node);
        if (found == nullptr || *found >= self->info.Size()) {
            return Result<Guid>::Failure(ErrorCode::NotFound);
        }

        return Result<Guid>::Success(self->info[*found].node);
    }

    static Result<Guid> LookupCopy(ObjectHandle node, void* user) noexcept {
        auto old = Lookup(node, user);
        if (!old) {
            return old;
        }

        return Result<Guid>::Success(
            PrefabDuplicatedNodeGuid(static_cast<const DuplicateGuids*>(user)->copy, old.Value()));
    }
};

// 값을 맞바꾼다(Array·ContentHash — 이동만 쓴다).
template <typename T>
void SwapPrefabCopyValue(T& left, T& right) noexcept {
    T held(Move(left));
    left = Move(right);
    right = Move(held);
}

// 사본 대표 칸 값이다(16.34.2절 D7·D8). 복제 쓰기 동안만 원본 메모리 칸과 맞바꾼다 — Write와
// Restore가 같은 맞바꾸기다(Restore는 성공한 Write 뒤에만 불린다).
class PrefabCopyFields final : public AssetDuplicateFields {
public:
    explicit PrefabCopyFields(Allocator& allocator) noexcept
        : nodeInfo(allocator), overrides(allocator), nested(allocator), aliases(allocator),
          crossReferences(allocator) {
    }

    Result<void> Write(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ObjectHandle asset) noexcept override {
        return SwapWithAsset(registry, access, asset);
    }

    void Restore(ObjectRegistry& registry, const ObjectAccessContext& access,
                 ObjectHandle asset) noexcept override {
        // 되돌리지 못하면 원본 메모리에 사본 칸이 남아 다음 저장이 원본을 덮는다 — 계약 위반이다.
        if (auto swapped = SwapWithAsset(registry, access, asset); !swapped) {
            Log::Error(LogPrefabDuplicate,
                       "Prefab duplicate could not restore the original prefab fields after "
                       "writing the copy: {Error}",
                       ErrorCodeName(swapped.Error()));
            platform::Fatal("Prefab duplicate left copy fields on the original prefab");
        }
    }

    Array<PrefabNodeInfo> nodeInfo;
    ContentHash contentRevision{};
    PrefabOverrideSet overrides;
    Array<PrefabPlacement> nested;
    Array<PrefabNodeAlias> aliases;
    Array<PrefabCrossReference> crossReferences;

private:
    // 칸을 asset과 맞바꾼다. asset을 쓰기로 얻지 못하면 아무것도 바꾸지 않는다.
    Result<void> SwapWithAsset(ObjectRegistry& registry, const ObjectAccessContext& access,
                               ObjectHandle asset) noexcept {
        auto borrowed = registry.ResolveForWrite<PrefabAsset>(access, asset);
        if (!borrowed) {
            return Result<void>::Failure(borrowed.Error());
        }

        auto pointer = borrowed.Value().Get();
        if (!pointer) {
            return Result<void>::Failure(pointer.Error());
        }

        PrefabAsset& prefab = *pointer.Value();
        SwapPrefabCopyValue(prefab.nodeInfo, nodeInfo);
        SwapPrefabCopyValue(prefab.contentRevision, contentRevision);
        SwapPrefabCopyValue(prefab.overrides, overrides);
        SwapPrefabCopyValue(prefab.nested, nested);
        SwapPrefabCopyValue(prefab.aliases, aliases);
        SwapPrefabCopyValue(prefab.crossReferences, crossReferences);
        return Result<void>::Success();
    }
};

// 원본 assetReferences에서 닿는 열린 PrefabAsset 표다(16.34.2절 D3 — 구성 걷기의 prefab 찾기).
struct PrefabCopyLookup {
    explicit PrefabCopyLookup(Allocator& allocator) noexcept : objects(allocator) {
    }

    HashMap<Guid, ObjectHandle> objects;
};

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

// 복제 hook prefab 찾기 위의 해석 공급이다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G6
// — 사본 키를 셀 자식 키 걷기). Package는 대표 객체의 바깥 끝이다.
struct PrefabCopySources {
    ObjectRegistry* registry = nullptr;
    const ObjectAccessContext* access = nullptr;
    const PrefabCopyLookup* prefabs = nullptr;
};

Result<void> WithPrefabCopy(AssetId asset, PrefabResolveSources::Visit visit, void* context,
                            AssetDiagnostic* failure, void* user) noexcept {
    auto fail = [&](ErrorCode error) noexcept {
        if (failure != nullptr && failure->error == ErrorCode::None) {
            failure->error = error;
            failure->asset = asset;
        }

        return Result<void>::Failure(error);
    };
    const auto& supply = *static_cast<const PrefabCopySources*>(user);
    const ObjectHandle* found = supply.prefabs->objects.Find(asset.value);
    if (found == nullptr) {
        return fail(ErrorCode::NotFound);
    }

    ObjectRegistry& registry = *supply.registry;
    const ObjectAccessContext& access = *supply.access;
    auto outermost = registry.GetOutermost(access, *found);
    if (!outermost) {
        return fail(outermost.Error());
    }

    auto package = registry.Resolve<Package>(access, outermost.Value());
    auto prefab = registry.Resolve<PrefabAsset>(access, *found);
    if (!package || !prefab) {
        return fail(!package ? package.Error() : prefab.Error());
    }

    auto packageValue = package.Value().Get();
    auto prefabValue = prefab.Value().Get();
    if (!packageValue || !prefabValue) {
        return fail(!packageValue ? packageValue.Error() : prefabValue.Error());
    }

    return visit(*packageValue.Value(), *prefabValue.Value(), context);
}

// 사본 해석 키의 자식 몫이다(16.39.2절 G6 — 묶음 자식은 그 기록의 키, 아니면 지금 키).
struct PrefabCopyKeys {
    explicit PrefabCopyKeys(Allocator& allocator) noexcept
        : referenced(allocator), addedTypes(allocator) {
    }

    ContentHash baseKey{};
    bool hasBase = false;
    Array<ContentHash> referenced;
    Array<TypeId> addedTypes;
};

// 묶음 자식 prefab의 기록 키다. 오류: 기록 오류(Error 로그 — 원본·자식 id).
Result<ContentHash> GroupRecordKey(AssetDuplicateGroup& group, AssetId original,
                                   AssetId child) noexcept {
    auto record = group.Record(child, PrefabDuplicateRecordKind);
    if (!record) {
        Log::Error(LogPrefabDuplicate,
                   "Prefab {Prefab} could not get the duplicate record of grouped prefab {Child}: "
                   "{Error}",
                   original.value, child.value, ErrorCodeName(record.Error()));
        return Result<ContentHash>::Failure(record.Error());
    }

    return Result<ContentHash>::Success(
        static_cast<const PrefabDuplicateRecord&>(*record.Value()).resolvedRevision);
}

// chain(원본 구성의 자식 키)에서 사본 키의 자식 몫을 센다. 오류: 기록 오류, 할당 실패.
Result<void> CollectPrefabCopyKeys(AssetDuplicateGroup& group, AssetId original,
                                   const PrefabChainKeys& chain, const PrefabOverrideSet& overrides,
                                   Span<const PrefabPlacement> nested,
                                   PrefabCopyKeys& out) noexcept {
    if (!out.referenced.TryReserve(chain.children.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PrefabChainChild& child : chain.children) {
        ContentHash key = child.key;
        if (!group.CopyOf(child.asset).IsNull()) {
            auto recorded = GroupRecordKey(group, original, child.asset);
            if (!recorded) {
                return Result<void>::Failure(recorded.Error());
            }

            key = recorded.Value();
        }

        if (child.base) {
            out.hasBase = true;
            out.baseKey = key;
        } else {
            (void)out.referenced.TryPushBack(key);
        }
    }

    return AppendPrefabAddedTypes(overrides, nested, out.addedTypes);
}

// 사본 해석 키다(16.39.2절 G6). 오류: ComputePrefabResolvedRevision의 오류.
Result<ContentHash> CountPrefabCopyKey(Allocator& allocator, TypeRegistry& types,
                                       const PrefabCopyKeys& keys, ContentHash contentRevision,
                                       uint32 objectCount, Span<const WorldBodyType> bodyTypes,
                                       Span<const WorldBodySubobject> bodySubobjects) noexcept {
    PrefabResolveKeyInput input{contentRevision, objectCount, bodyTypes, bodySubobjects};
    input.baseKey = keys.hasBase ? &keys.baseKey : nullptr;
    input.referencedKeys = keys.referenced.View();
    input.addedTypes = keys.addedTypes.View();
    return ComputePrefabResolvedRevision(allocator, types, ClassDefaultsConfiguration::Editor,
                                         input);
}

// 중첩 배치 하나의 층 지역 대응 쌍이다(placement는 그 배치 번호 — 16.39.2절 G7: 배치 집합 안에서
// 그 배치 자신을 가리키는 값은 틀 없는 지역 꼴이다).
struct PrefabLocalRemap {
    usize placement = 0;
    EntityRemap pair{};
};

// 사본 중첩 배치마다 Entity 틀 머리를 사본에서 파생하고(16.34.2절 D2), 펼친 노드 대응(옛 틀 → 새
// 틀)을 out 끝에 더한다(D3 — from 정렬은 호출자가 한다). 묶음 복제면 지역 값 쌍이 묶음 층 대응을
// 따른다(16.39.2절 G7 — Derive(옛 틀, v) → Derive(새 틀, v')). 바뀐 지역 쌍(v → v', v ≠ v')은
// 배치 차례로 locals 끝에 더한다(배치 안은 from 정렬). 오류: 구성 걷기·쌍 합치기의 오류, 할당 실패.
Result<void> RenumberPrefabCopyFrames(Allocator& allocator, const EntityRemapAssets& assets,
                                      AssetDuplicateGroup* group, AssetId copy,
                                      Array<PrefabPlacement>& nested, Array<EntityRemap>& out,
                                      Array<PrefabLocalRemap>& locals) noexcept {
    for (usize index = 0; index < nested.Size(); ++index) {
        PrefabPlacement& placement = nested[index];
        Array<EntityRemap> nodes(allocator);
        if (auto added =
                prefab_editor_detail::AddPrefabPlacementEntities(&assets, group, placement, nodes);
            !added) {
            return added;
        }

        if (auto merged = prefab_editor_detail::MergePrefabEntityPairs(nodes); !merged) {
            return merged;
        }

        Array<Guid> before(allocator);
        if (placement.entityFrame.IsEmpty()) {
            if (!before.TryPushBack(placement.instanceGuid)) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        } else if (!before.TryAppend(placement.entityFrame.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        Array<Guid> after(allocator);
        if (!after.TryAppend(before.View()) || !out.TryReserve(out.Size() + nodes.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        after[0] = PrefabDuplicatedNodeGuid(copy, before[0]);
        for (const EntityRemap& node : nodes) {
            (void)out.TryPushBack(EntityRemap{DerivePrefabAddressEntity(before.View(), node.from),
                                              DerivePrefabAddressEntity(after.View(), node.to)});
            if (!(node.from == node.to) && !locals.TryPushBack(PrefabLocalRemap{index, node})) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        placement.entityFrame = Move(after);
    }

    return Result<void>::Success();
}

bool PrefabCopyRemapLess(const EntityRemap& left, const EntityRemap& right) noexcept {
    return GuidLess(left.from, right.from);
}

// 사본 중첩 배치 집합의 SoftEntityId 값을 table(바깥 대응 — from 정렬)로 고친다(16.34.2절 D4).
// locals(RenumberPrefabCopyFrames의 배치별 층 지역 대응)가 있는 배치는 table과 합친 표로 고친다
// (16.39.2절 G7). 오류: 합친 표의 from 겹침 InvalidArgument(Error 로그 — 원본에 이미 frame 겹침이
// 있다), 값 바꾸기의 오류, 할당 실패.
Result<void> RemapPrefabCopySets(Allocator& allocator, Array<PrefabPlacement>& nested,
                                 Span<const EntityRemap> table,
                                 Span<const PrefabLocalRemap> locals = {}) noexcept {
    usize cursor = 0;
    for (usize index = 0; index < nested.Size(); ++index) {
        PrefabPlacement& placement = nested[index];
        usize end = cursor;
        while (end < locals.Size() && locals[end].placement == index) {
            ++end;
        }

        if (end == cursor) {
            if (auto remapped = prefab_editor_detail::RemapPrefabOverrideSetEntities(
                    allocator, placement.overrides, table);
                !remapped) {
                return remapped;
            }

            continue;
        }

        Array<EntityRemap> merged(allocator);
        if (!merged.TryReserve(table.Size() + (end - cursor)) || !merged.TryAppend(table)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (usize at = cursor; at < end; ++at) {
            (void)merged.TryPushBack(locals[at].pair);
        }

        cursor = end;
        algo::Sort(merged.View(), &PrefabCopyRemapLess);
        for (usize at = 1; at < merged.Size(); ++at) {
            if (merged[at - 1].from == merged[at].from) {
                Log::Error(
                    LogPrefabDuplicate,
                    "Nested placement {InstanceHigh}:{InstanceLow} has a local entity id "
                    "{High}:{Low} equal to an outer expanded entity id; the original already "
                    "has overlapping entity frames",
                    placement.instanceGuid.high, placement.instanceGuid.low, merged[at].from.high,
                    merged[at].from.low);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        if (auto remapped = prefab_editor_detail::RemapPrefabOverrideSetEntities(
                allocator, placement.overrides, merged.View());
            !remapped) {
            return remapped;
        }
    }

    return Result<void>::Success();
}

// 묶음 prefab 층 노드 node의 사본 NodeGuid다(16.39.2절 G7 — 기록 nodes, 없으면 그대로). 오류: 기록
// 오류(Error 로그).
Result<Guid> MapGroupPrefabNode(AssetDuplicateGroup& group, AssetId prefab,
                                const Guid& node) noexcept {
    auto found = group.Record(prefab, PrefabDuplicateRecordKind);
    if (!found) {
        Log::Error(LogPrefabDuplicate,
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
    auto layer =
        prefab_editor_detail::FindPrefabAddressLayer(assets, &group, start, true, set, path);
    if (!layer) {
        return Result<bool>::Failure(layer.Error());
    }

    const prefab_editor_detail::PrefabAddressLayer& found = layer.Value();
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

// 사본 칸의 묶음 층 주소를 바꾼다(16.39.2절 G7): 중첩 집합 주소(층 = 그 중첩 prefab), variant 자기
// 집합 주소(층 = base), crossReferences 대상·노드 별칭 to(경로가 있을 때 — 층 = 복제하는 prefab
// 자신, 빈 경로는 D5가 바꾼다). 바꾼 수를 준다. 오류: 층 찾기·기록 오류.
Result<usize> RemapGroupCopyAddresses(const EntityRemapAssets& assets, AssetDuplicateGroup& group,
                                      AssetId original, AssetId base,
                                      PrefabCopyFields& copy) noexcept {
    usize changed = 0;
    if (!base.IsNull()) {
        auto own = RemapGroupSetAddresses(assets, group, base, copy.overrides);
        if (!own) {
            return own;
        }

        changed += own.Value();
    }

    for (PrefabPlacement& placement : copy.nested) {
        auto inner =
            RemapGroupSetAddresses(assets, group, placement.prefab.asset, placement.overrides);
        if (!inner) {
            return inner;
        }

        changed += inner.Value();
    }

    for (PrefabCrossReference& row : copy.crossReferences) {
        if (row.target.instancePath.IsEmpty()) {
            continue;
        }

        auto moved = RemapGroupAddressNode(assets, group, original, nullptr,
                                           row.target.instancePath.View(), row.target.node);
        if (!moved) {
            return Result<usize>::Failure(moved.Error());
        }

        changed += moved.Value() ? 1 : 0;
    }

    for (PrefabNodeAlias& alias : copy.aliases) {
        if (alias.toPath.IsEmpty()) {
            continue;
        }

        auto moved =
            RemapGroupAddressNode(assets, group, original, nullptr, alias.toPath.View(), alias.to);
        if (!moved) {
            return Result<usize>::Failure(moved.Error());
        }

        changed += moved.Value() ? 1 : 0;
    }

    if (changed != 0) {
        algo::Sort(copy.crossReferences.View(), &PrefabCrossReferenceLess);
    }

    return Result<usize>::Success(changed);
}

// variant 자기 집합(copy)의 SoftEntityId 값을 기준 층 대응으로 바꾼다(16.39.2절 G7 — 기준을 뿌리
// 일로, 원본 자기 집합 original을 배치 집합으로 한 걷기 쌍 중 바뀐 것. variant 층 접두는 비어 값이
// 층 지역 값이다). 바뀐 대응 수를 준다. 걷기 임시 배치의 instanceGuid는 variant id 값이다(걷기
// 로그의 배치 표시가 그 variant를 가리킨다). 오류: 걷기·쌍 합치기·값 바꾸기의 오류, 할당 실패.
Result<usize> RemapGroupVariantValues(Allocator& allocator, const EntityRemapAssets& assets,
                                      AssetDuplicateGroup& group, AssetId variant, AssetId base,
                                      const PrefabOverrideSet& original,
                                      PrefabOverrideSet& copy) noexcept {
    PrefabPlacement root(allocator);
    root.instanceGuid = variant.value;
    root.prefab.asset = base;
    if (!CopyPrefabOverrideSet(original, root.overrides)) {
        return Result<usize>::Failure(ErrorCode::OutOfMemory);
    }

    Array<EntityRemap> pairs(allocator);
    if (auto added = prefab_editor_detail::AddPrefabPlacementEntities(&assets, &group, root, pairs);
        !added) {
        return Result<usize>::Failure(added.Error());
    }

    if (auto merged = prefab_editor_detail::MergePrefabEntityPairs(pairs); !merged) {
        return Result<usize>::Failure(merged.Error());
    }

    usize kept = 0;
    for (usize index = 0; index < pairs.Size(); ++index) {
        if (!(pairs[index].from == pairs[index].to)) {
            pairs[kept] = pairs[index];
            ++kept;
        }
    }

    (void)pairs.TryResize(kept);
    if (kept == 0) {
        return Result<usize>::Success(0);
    }

    if (auto remapped =
            prefab_editor_detail::RemapPrefabOverrideSetEntities(allocator, copy, pairs.View());
        !remapped) {
        return Result<usize>::Failure(remapped.Error());
    }

    return Result<usize>::Success(kept);
}

// asset이 묶음 원본이면 그 사본 id, 아니면 그대로다.
AssetId GroupCopyOrSelf(const AssetDuplicateGroup& group, AssetId asset) noexcept {
    const AssetId copied = group.CopyOf(asset);
    return copied.IsNull() ? asset : copied;
}

// 집합의 추가 중첩 prefab 칸을 묶음 사본 id로 바꾼다. 바꿨으면 true다.
bool MapGroupAddedPrefabs(const AssetDuplicateGroup& group, PrefabOverrideSet& set) noexcept {
    bool changed = false;
    for (PrefabAddedNode& added : set.added) {
        const AssetId mapped = GroupCopyOrSelf(group, added.prefab.asset);
        changed = changed || !(mapped == added.prefab.asset);
        added.prefab.asset = mapped;
    }

    return changed;
}

// 사본 revision을 셀 임시 구성이다(16.39.2절 G8 — 칸은 원본 id로 두고 셀 때만 묶음 사본 id를 쓴다).
struct PrefabCountComposition {
    explicit PrefabCountComposition(Allocator& allocator) noexcept
        : overrides(allocator), nested(allocator) {
    }

    AssetId base{};
    PrefabOverrideSet overrides;
    Array<PrefabPlacement> nested;
};

// copy 칸(기준 base)의 Soft id 칸(base, nested prefab, 자기·중첩 집합의 추가 중첩 prefab)을 묶음
// 사본 id로 바꾼 사본을 out에 만든다. 하나라도 바뀌었으면 true다. 오류: 할당 실패.
Result<bool> MakePrefabCountComposition(Allocator& allocator, const AssetDuplicateGroup& group,
                                        AssetId base, const PrefabOverrideSet& overrides,
                                        Span<const PrefabPlacement> nested,
                                        PrefabCountComposition& out) noexcept {
    if (!CopyPrefabOverrideSet(overrides, out.overrides) || !out.nested.TryReserve(nested.Size())) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PrefabPlacement& placement : nested) {
        PrefabPlacement made(allocator);
        if (!GeneratedType<PrefabPlacement>::CopyValue(made, placement, allocator) ||
            !out.nested.TryPushBack(Move(made))) {
            return Result<bool>::Failure(ErrorCode::OutOfMemory);
        }
    }

    out.base = GroupCopyOrSelf(group, base);
    bool changed = !(out.base == base);
    changed = MapGroupAddedPrefabs(group, out.overrides) || changed;
    for (PrefabPlacement& placement : out.nested) {
        const AssetId mapped = GroupCopyOrSelf(group, placement.prefab.asset);
        changed = changed || !(mapped == placement.prefab.asset);
        placement.prefab.asset = mapped;
        changed = MapGroupAddedPrefabs(group, placement.overrides) || changed;
    }

    return Result<bool>::Success(changed);
}

// 사본 revision을 셀 구성 view다(16.39.2절 G8). 묶음이 없으면 copy 칸 그대로, 있으면 storage에 만든
// 임시 구성이다. 오류: 할당 실패.
Result<PrefabCompositionView> MakePrefabCountView(Allocator& allocator,
                                                  const AssetDuplicateGroup* group, AssetId base,
                                                  const PrefabCopyFields& copy,
                                                  Span<const PrefabPathAlias> pathAliases,
                                                  PrefabCountComposition& storage) noexcept {
    if (group == nullptr) {
        return Result<PrefabCompositionView>::Success(
            PrefabCompositionView{base, &copy.overrides, copy.nested.View(),
                                  copy.crossReferences.View(), copy.aliases.View(), pathAliases});
    }

    if (auto made = MakePrefabCountComposition(allocator, *group, base, copy.overrides,
                                               copy.nested.View(), storage);
        !made) {
        return Result<PrefabCompositionView>::Failure(made.Error());
    }

    return Result<PrefabCompositionView>::Success(
        PrefabCompositionView{storage.base, &storage.overrides, storage.nested.View(),
                              copy.crossReferences.View(), copy.aliases.View(), pathAliases});
}

// 본문 다시 매기기의 user다(issue = D1, deriveExpanded = 중첩 배치 대응 — 16.34.2절 D3).
struct PrefabCopyRemap {
    AssetId copy{};
    Span<const EntityRemap> nested;
};

Result<Guid> IssuePrefabCopyNode(void* user, Guid old) noexcept {
    return Result<Guid>::Success(
        PrefabDuplicatedNodeGuid(static_cast<const PrefabCopyRemap*>(user)->copy, old));
}

Result<void> DerivePrefabCopyNested(void* user, Array<EntityRemap>& out) noexcept {
    if (!out.TryAppend(static_cast<const PrefabCopyRemap*>(user)->nested)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

// 원본 노드마다 새 NodeGuid를 out에 담는다(16.34.2절 D1 — 선언 subobject는 새 소유 NodeGuid에서
// 파생, 소유 노드는 NodeTable의 outer다). 오류: NodeTable과 nodeInfo가 어긋남 CorruptData, 할당
// 실패.
Result<void> RenamePrefabCopyNodes(AssetId copy, Span<const PrefabNodeInfo> info,
                                   Span<const GraphNodeTableEntry> table,
                                   Array<Guid>& out) noexcept {
    if (table.Size() != info.Size()) {
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (!out.TryResize(info.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < info.Size(); ++node) {
        if (info[node].kind != PrefabNodeKind::ClassSubobject) {
            out[node] = PrefabDuplicatedNodeGuid(copy, info[node].node);
            continue;
        }

        const usize outer = table[node].outer;
        if (outer == 0 || outer > node) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        out[node] = PrefabSubobjectNodeGuid(out[outer - 1], info[node].subobject);
    }

    return Result<void>::Success();
}

// 새 nodeInfo(after)가 원본 행(before)마다 새 NodeGuid(renamed)·같은 kind·SubobjectGuid 행
// 하나씩인지 보고 옛 번호 → 새 번호를 numbers에 담는다(16.34.2절 D5·D6). 어긋나면 false다. 오류:
// 할당 실패.
Result<bool> MatchPrefabCopyNodes(Allocator& allocator, Span<const PrefabNodeInfo> before,
                                  Span<const Guid> renamed, Span<const PrefabNodeInfo> after,
                                  Array<uint32>& numbers) noexcept {
    if (before.Size() != after.Size() || renamed.Size() != before.Size()) {
        return Result<bool>::Success(false);
    }

    HashMap<Guid, uint32> index(allocator);
    Array<bool> taken(allocator);
    if (!index.Reserve(after.Size()) || !taken.TryResize(after.Size()) ||
        !numbers.TryResize(before.Size())) {
        return Result<bool>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < after.Size(); ++node) {
        auto inserted = index.Insert(after[node].node, static_cast<uint32>(node));
        if (!inserted) {
            return Result<bool>::Failure(inserted.Error());
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            return Result<bool>::Success(false);
        }
    }

    for (usize node = 0; node < before.Size(); ++node) {
        const uint32* found = index.Find(renamed[node]);
        if (found == nullptr || taken[*found]) {
            return Result<bool>::Success(false);
        }

        const PrefabNodeInfo& made = after[*found];
        if (made.kind != before[node].kind || !(made.subobject == before[node].subobject)) {
            return Result<bool>::Success(false);
        }

        taken[*found] = true;
        numbers[node] = *found;
    }

    return Result<bool>::Success(true);
}

// 다시 인코딩한 본문 타입 표·subobject 표가 원본과 같은지다(16.34.2절 D6 — 노드 이름만 바뀌었다).
bool SamePrefabCopyTables(const WorldBodyDescription& description, Span<const WorldBodyType> types,
                          Span<const WorldBodySubobject> subobjects) noexcept {
    if (description.types.Size() != types.Size() ||
        description.subobjects.Size() != subobjects.Size()) {
        return false;
    }

    for (usize index = 0; index < types.Size(); ++index) {
        const WorldBodyType& made = description.types[index];
        const WorldBodyType& kept = types[index];
        if (made.type != kept.type || made.schemaVersion != kept.schemaVersion ||
            made.classDefaults != kept.classDefaults) {
            return false;
        }
    }

    for (usize index = 0; index < subobjects.Size(); ++index) {
        const WorldBodySubobject& made = description.subobjects[index];
        const WorldBodySubobject& kept = subobjects[index];
        if (made.owner != kept.owner || made.subobject != kept.subobject ||
            made.defaults != kept.defaults) {
            return false;
        }
    }

    return true;
}

// 본문 대상 노드 별칭의 to와 crossReferences referrer를 새 노드로 바꾸고 행을 다시
// 정렬한다(16.34.2절 D5). 오류: 별칭 대상이 본문 노드가 아님·referrer가 범위 밖 CorruptData(원본 칸
// 손상), 할당 실패.
Result<void> RenamePrefabCopyRows(Allocator& allocator, Span<const PrefabNodeInfo> before,
                                  Span<const Guid> renamed, Span<const uint32> numbers,
                                  Array<PrefabNodeAlias>& aliases,
                                  Array<PrefabCrossReference>& rows) noexcept {
    HashMap<Guid, uint32> index(allocator);
    if (!index.Reserve(before.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < before.Size(); ++node) {
        if (auto inserted = index.Insert(before[node].node, static_cast<uint32>(node)); !inserted) {
            return Result<void>::Failure(inserted.Error());
        }
    }

    for (PrefabNodeAlias& alias : aliases) {
        if (!alias.toPath.IsEmpty()) {
            continue;
        }

        const uint32* found = index.Find(alias.to);
        if (found == nullptr) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        alias.to = renamed[*found];
    }

    for (PrefabCrossReference& row : rows) {
        if (row.referrer >= numbers.Size()) {
            return Result<void>::Failure(ErrorCode::CorruptData);
        }

        row.referrer = numbers[row.referrer];
    }

    algo::Sort(rows.View(), &PrefabCrossReferenceLess);
    return Result<void>::Success();
}

// 복제 실패 원인을 남긴다(sink는 오류만 받는다 — 조용히 실패하지 않는다).
Result<void> DuplicateFailed(AssetId original, const char* step, ErrorCode error) noexcept {
    Log::Error(LogPrefabDuplicate, "Prefab {Prefab} duplicate failed while {Step}: {Error}",
               original.value, step, ErrorCodeName(error));
    return Result<void>::Failure(error);
}

// 저장한 revision이 지금 코드의 값과 다르다(낡은 prefab — 16.34.2절 D6).
Result<void> DuplicateStale(AssetId original) noexcept {
    Log::Error(LogPrefabDuplicate,
               "Prefab {Prefab} body no longer encodes to its saved content revision (class "
               "layouts, defaults or the body format changed since it was saved); save it "
               "again before duplicating it",
               original.value);
    return Result<void>::Failure(ErrorCode::Unsupported);
}

// 원본 패키지 bulk 읽기다(복제 hook은 sink, 기록 hook은 묶음 — 31-GroupDuplicate.ko.md 16.39.2절
// G6). user는 read가 해석한다.
struct PrefabCopyBulk {
    AssetDuplicateBulkReader read = nullptr;
    void* user = nullptr;
};

// 복제 계산 결과다(쓰기 없음 — 16.34.2절 D8·16.39.2절 G6). fields가 null이면 바꿀 것이
// 없다(variant· 빈 prefab에 payload Soft 값도 없음). hasBody면 bytes가 사본 본문이다(body ref
// 자리에 쓴다). nodes는 원본 NodeGuid → 사본 NodeGuid(선언 subobject 포함), entities는 본문 Actor
// Entity와 중첩 펼친 값의 옛 → 새 대응이다(둘 다 from 정렬·중복 없음).
struct PrefabCopyPlan {
    explicit PrefabCopyPlan(Allocator& allocator) noexcept
        : bytes(allocator), nodes(allocator), entities(allocator) {
    }

    UniquePtr<PrefabCopyFields> fields;
    BulkDataRef body{};
    bool hasBody = false;
    Array<uint8> bytes;
    Array<EntityRemap> nodes;
    Array<EntityRemap> entities;
    // 사본 해석 키다(묶음이 있을 때만 센다 — G6 기록 resolvedRevision).
    ContentHash resolvedRevision{};
};

// PrefabAsset 복제 계산이다(16.34.2절 D8 — 쓰기는 부르는 쪽이 한다). 원본 본문을 정책 없는 임시
// Registry로 해석하고(모든 root) 옛 정규화 revision을 대조한 뒤(어긋나면 Unsupported와 "다시 저장"
// 로그), 본문 NodeGuid·Actor entityGuid(D1)와 중첩 배치 Entity 틀(D2)을 사본 id에서 파생한 값으로
// 바꾸고, 본문·중첩 집합의 SoftEntityId(D3·D4)와 노드를 가리키는 칸(D5)을 따라 고친다. 원본 자신을
// 가리키는 Soft 값은 사본 id로 바꿔 다시 인코딩한다. 결과(사본 본문 byte·사본 칸·노드와 Entity
// 대응)는 out에 담는다(원본 패키지·메모리 칸은 바뀌지 않는다). 모르는 타입은 건너뛰지
// 않는다(NotFound). variant와 빈 prefab(본문·중첩 모두 없음)은 바꿀 것이 없다. 본문 없이 중첩만
// 있는 prefab은 틀·집합 값과 revision만 바꾼다. 원본 본문은 bulk로 읽는다.
Result<void> PreparePrefabCopy(const AssetTypeHookContext& context, PrefabCopyBulk bulk,
                               PrefabCopyPlan& out) noexcept {
    ObjectRegistry& registry = context.registry;
    Allocator& allocator = registry.ObjectAllocator();
    auto fields = UniquePtr<PrefabCopyFields>::TryMake(allocator, allocator);
    if (!fields) {
        return Result<void>::Failure(fields.Error());
    }

    PrefabCopyFields& copy = *fields.Value();
    BulkDataRef body{};
    AssetId original{};
    ContentHash revision{};
    uint32 objectCount = 0;
    Array<PrefabNodeInfo> info(allocator);
    Array<WorldBodyType> types(allocator);
    Array<WorldBodySubobject> subobjects(allocator);
    Array<ObjectHandle> references(allocator);
    // 구성 칸 사본이다(revision v2 대조 — 15.29.3절). nested·crossReferences·aliases는 원본 값이고
    // 사본 값은 copy에 따로 만든다.
    AssetId base{};
    PrefabOverrideSet overrides(allocator);
    Array<PrefabPlacement> nested(allocator);
    Array<PrefabCrossReference> crossReferences(allocator);
    // 주소 별칭 사본이다(revision의 별칭 칸 — Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절).
    Array<PrefabNodeAlias> aliases(allocator);
    // 접두 별칭 사본이다(revision의 접두 별칭 칸 — 24-Pf7e3OneLevel 16.33.12절). 사본도 같다.
    Array<PrefabPathAlias> pathAliases(allocator);
    {
        auto asset = registry.Resolve<PrefabAsset>(context.access, context.object);
        if (!asset) {
            return Result<void>::Failure(asset.Error());
        }

        auto value = asset.Value().Get();
        if (!value) {
            return Result<void>::Failure(value.Error());
        }

        const PrefabAsset& prefab = *value.Value();
        body = prefab.body;
        original = prefab.Id();
        revision = prefab.contentRevision;
        objectCount = prefab.objectCount;
        base = prefab.base.asset;
        bool copied = info.TryAppend(prefab.nodeInfo.View()) &&
                      types.TryAppend(prefab.bodyTypes.View()) &&
                      subobjects.TryAppend(prefab.bodySubobjects.View()) &&
                      references.TryAppend(prefab.assetReferences.View()) &&
                      CopyPrefabOverrideSet(prefab.overrides, overrides) &&
                      CopyPrefabOverrideSet(prefab.overrides, copy.overrides) &&
                      nested.TryReserve(prefab.nested.Size()) &&
                      copy.nested.TryReserve(prefab.nested.Size()) &&
                      crossReferences.TryReserve(prefab.crossReferences.Size()) &&
                      copy.crossReferences.TryReserve(prefab.crossReferences.Size()) &&
                      aliases.TryReserve(prefab.aliases.Size()) &&
                      copy.aliases.TryReserve(prefab.aliases.Size()) &&
                      pathAliases.TryReserve(prefab.pathAliases.Size());
        for (usize index = 0; copied && index < prefab.nested.Size(); ++index) {
            PrefabPlacement placement(allocator);
            PrefabPlacement made(allocator);
            copied =
                GeneratedType<PrefabPlacement>::CopyValue(placement, prefab.nested[index],
                                                          allocator) &&
                GeneratedType<PrefabPlacement>::CopyValue(made, prefab.nested[index], allocator) &&
                nested.TryPushBack(Move(placement)) && copy.nested.TryPushBack(Move(made));
        }

        for (usize index = 0; copied && index < prefab.crossReferences.Size(); ++index) {
            PrefabCrossReference row(allocator);
            PrefabCrossReference made(allocator);
            copied = GeneratedType<PrefabCrossReference>::CopyValue(
                         row, prefab.crossReferences[index], allocator) &&
                     GeneratedType<PrefabCrossReference>::CopyValue(
                         made, prefab.crossReferences[index], allocator) &&
                     crossReferences.TryPushBack(Move(row)) &&
                     copy.crossReferences.TryPushBack(Move(made));
        }

        for (usize index = 0; copied && index < prefab.aliases.Size(); ++index) {
            PrefabNodeAlias alias(allocator);
            PrefabNodeAlias made(allocator);
            copied =
                GeneratedType<PrefabNodeAlias>::CopyValue(alias, prefab.aliases[index],
                                                          allocator) &&
                GeneratedType<PrefabNodeAlias>::CopyValue(made, prefab.aliases[index], allocator) &&
                aliases.TryPushBack(Move(alias)) && copy.aliases.TryPushBack(Move(made));
        }

        for (usize index = 0; copied && index < prefab.pathAliases.Size(); ++index) {
            PrefabPathAlias alias(allocator);
            copied = GeneratedType<PrefabPathAlias>::CopyValue(alias, prefab.pathAliases[index],
                                                               allocator) &&
                     pathAliases.TryPushBack(Move(alias));
        }

        if (!copied) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    // Soft 값 바꾸기 표다(Docs/Design/Prefab/31-GroupDuplicate.ko.md 16.39.2절 G3·G5): 묶음 복제는
    // 묶음 표, 평범한 복제는 원본 → 사본 하나다.
    const PackageAssetRemap selfTable[] = {{original, context.asset}};
    const Span<const PackageAssetRemap> softTable = context.group != nullptr
                                                        ? context.group->Table()
                                                        : Span<const PackageAssetRemap>(selfTable);
    // 사본 칸 override 집합 payload 안 Soft 값(writer·리플렉션 인코딩이 보지 못한다 — G5).
    usize rewritten = 0;
    {
        auto own = RewritePrefabOverrideSoftValues(allocator, copy.overrides, softTable);
        if (!own) {
            return DuplicateFailed(original, "rewriting the override soft values", own.Error());
        }

        rewritten += own.Value();
        for (PrefabPlacement& placement : copy.nested) {
            auto inner = RewritePrefabOverrideSoftValues(allocator, placement.overrides, softTable);
            if (!inner) {
                return DuplicateFailed(original, "rewriting the nested override soft values",
                                       inner.Error());
            }

            rewritten += inner.Value();
        }
    }

    const PrefabCompositionView composition{base,           &overrides,
                                            nested.View(),  crossReferences.View(),
                                            aliases.View(), pathAliases.View()};
    AssetDuplicateGroup* group = context.group;

    // 구성 걷기·주소 층 찾기의 prefab 찾기다(원본 assetReferences에서 닿는 열린 prefab과 복제하는
    // prefab 자신 — crossReferences·별칭 경로가 자신에서 시작한다, 16.39.2절 G7).
    PrefabCopyLookup prefabs(allocator);
    EntityRemapAssets assets;
    assets.registry = &registry;
    assets.access = &context.access;
    assets.find = &FindPrefabCopyAsset;
    assets.user = &prefabs;
    if (!copy.nested.IsEmpty() || group != nullptr) {
        if (auto collected = CollectPrefabCopyAssets(allocator, registry, context.access,
                                                     references.View(), prefabs);
            !collected) {
            return DuplicateFailed(original, "collecting the nested prefabs", collected.Error());
        }

        if (auto self = prefabs.objects.Insert(original.value, context.object); !self) {
            return DuplicateFailed(original, "collecting the nested prefabs", self.Error());
        }
    }

    // 중첩 배치 새 틀과 펼친 노드 대응이다(D2·D3 — from 정렬).
    Array<EntityRemap> frames(allocator);
    // 배치별 층 지역 대응이다(G7 — 배치 집합 안 지역 값).
    Array<PrefabLocalRemap> locals(allocator);
    if (!copy.nested.IsEmpty()) {
        if (auto renumbered = RenumberPrefabCopyFrames(allocator, assets, group, context.asset,
                                                       copy.nested, frames, locals);
            !renumbered) {
            return DuplicateFailed(original, "renumbering the nested entity frames",
                                   renumbered.Error());
        }

        algo::Sort(frames.View(), &PrefabCopyRemapLess);
        // 서로 다른 중첩 배치의 펼친 Entity가 같다(원본에 이미 frame 겹침이 있다 — 대응을 정할 수
        // 없다).
        for (usize index = 1; index < frames.Size(); ++index) {
            if (frames[index - 1].from == frames[index].from) {
                Log::Error(LogPrefabDuplicate,
                           "Prefab {Prefab} nested placements expand to the same entity id "
                           "{High}:{Low}; the original already has overlapping entity frames",
                           original.value, frames[index].from.high, frames[index].from.low);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    // 묶음 층 대응(16.39.2절 G7): variant 자기 집합 값, 사본 칸 주소 node. 걷기가 원본 주소로 옛
    // 값을 센 뒤에 바꾼다.
    usize grouped = 0;
    // 사본 해석 키의 자식 몫이다(G6 — 묶음이 있을 때만 채운다).
    PrefabCopyKeys keys(allocator);
    if (group != nullptr) {
        if (!base.IsNull()) {
            auto values = RemapGroupVariantValues(allocator, assets, *group, original, base,
                                                  overrides, copy.overrides);
            if (!values) {
                return DuplicateFailed(original, "remapping the variant override entities",
                                       values.Error());
            }

            grouped += values.Value();
        }

        auto moved = RemapGroupCopyAddresses(assets, *group, original, base, copy);
        if (!moved) {
            return DuplicateFailed(original, "remapping the group override addresses",
                                   moved.Error());
        }

        grouped += moved.Value();

        // 원본 구성의 자식 키를 걷기로 얻는다(G6 — 묶음 밖 자식의 지금 키, G7 baseRevision 대조).
        PrefabCopySources supply{&registry, &context.access, &prefabs};
        PrefabResolveSources sources;
        sources.with = &WithPrefabCopy;
        sources.user = &supply;
        sources.names = registry.Names();
        const PrefabChainRoot chainRoot{original,          revision, objectCount, types.View(),
                                        subobjects.View(), base,     &overrides,  nested.View()};
        PrefabChainKeys chain(allocator);
        if (auto walked = CheckPrefabResolveChain(sources, allocator, context.types,
                                                  ClassDefaultsConfiguration::Editor, chainRoot,
                                                  nullptr, &chain);
            !walked) {
            return DuplicateFailed(original, "walking the composition keys", walked.Error());
        }

        // 중첩 배치 baseRevision(G7): 원본 값이 원형의 지금 키와 같으면 기록 키로 쓴다(낡았으면
        // 옛 값 그대로 — 원형 바뀜 Warning을 지킨다). writer가 바꾸지 않는 값이라 칸에 바로 쓴다.
        const usize firstNested = base.IsNull() ? 0 : 1;
        for (usize index = 0; index < copy.nested.Size(); ++index) {
            // 걷기 결과와 구성이 어긋나면 불변식 위반이다(행이 모자람·다른 prefab).
            if (index >= nested.Size() || firstNested + index >= chain.children.Size() ||
                !(chain.children[firstNested + index].asset == nested[index].prefab.asset)) {
                Log::Error(LogPrefabDuplicate,
                           "Prefab {Prefab} composition keys do not match nested instance "
                           "{Index}; the duplicate is refused",
                           original.value, static_cast<uint64>(index));
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }

            const PrefabChainChild& row = chain.children[firstNested + index];
            if (group->CopyOf(row.asset).IsNull() || !(nested[index].baseRevision == row.key)) {
                continue;
            }

            auto recorded = GroupRecordKey(*group, original, row.asset);
            if (!recorded) {
                return Result<void>::Failure(recorded.Error());
            }

            if (!(copy.nested[index].baseRevision == recorded.Value())) {
                copy.nested[index].baseRevision = recorded.Value();
                ++grouped;
            }
        }

        if (auto collected =
                CollectPrefabCopyKeys(*group, original, chain, overrides, nested.View(), keys);
            !collected) {
            return DuplicateFailed(original, "collecting the copy key inputs", collected.Error());
        }
    }

    // 사본 해석 키를 센다(묶음이 있을 때만 — G6). contentRevision은 사본 값이다.
    auto countKey = [&](ContentHash contentRevision) noexcept -> Result<void> {
        if (group == nullptr) {
            return Result<void>::Success();
        }

        auto key = CountPrefabCopyKey(allocator, context.types, keys, contentRevision, objectCount,
                                      types.View(), subobjects.View());
        if (!key) {
            return DuplicateFailed(original, "counting the copy resolved revision", key.Error());
        }

        out.resolvedRevision = key.Value();
        return Result<void>::Success();
    };

    // variant(본문·중첩 없음 — D2)와 빈 프리팹(본문·중첩 모두 없음)은 다시 매길 것이 없다. payload
    // Soft 값·묶음 층 대응·셀 구성의 Soft id(G8)가 바뀌었으면 칸과 revision만 바꾼다(아래 본문 없는
    // 길).
    if (!base.IsNull() || (info.IsEmpty() && nested.IsEmpty())) {
        bool composed = false;
        if (group != nullptr) {
            PrefabCountComposition probe(allocator);
            auto made = MakePrefabCountComposition(allocator, *group, base, copy.overrides,
                                                   copy.nested.View(), probe);
            if (!made) {
                return DuplicateFailed(original, "composing the copy revision input", made.Error());
            }

            composed = made.Value();
        }

        // 바꿀 것이 없으면 사본 contentRevision은 원본과 같다(키도 같다).
        if (rewritten == 0 && grouped == 0 && !composed) {
            return countKey(revision);
        }

        if (!info.IsEmpty()) {
            Log::Error(LogPrefabDuplicate,
                       "Prefab variant {Prefab} has a body; a variant copy does not renumber "
                       "body nodes",
                       original.value);
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    // 본문 없는 prefab(중첩만)은 본문을 다시 인코딩하지 않는다(revision은 빈 본문과 구성의 해시 —
    // 저장과 같다).
    if (info.IsEmpty()) {
        NamePool* names = registry.Names();
        if (names == nullptr) {
            return DuplicateFailed(original, "checking the content revision",
                                   ErrorCode::InvalidArgument);
        }

        auto saved = ComputePrefabContentRevision(*names, {}, {}, composition);
        if (!saved) {
            return DuplicateFailed(original, "checking the content revision", saved.Error());
        }

        if (!(saved.Value() == revision)) {
            return DuplicateStale(original);
        }

        if (auto remapped =
                RemapPrefabCopySets(allocator, copy.nested, frames.View(), locals.View());
            !remapped) {
            return DuplicateFailed(original, "remapping the nested overrides", remapped.Error());
        }

        PrefabCountComposition counting(allocator);
        auto countView =
            MakePrefabCountView(allocator, group, base, copy, pathAliases.View(), counting);
        if (!countView) {
            return DuplicateFailed(original, "counting the copy revision", countView.Error());
        }

        auto counted = ComputePrefabContentRevision(*names, {}, {}, countView.Value());
        if (!counted) {
            return DuplicateFailed(original, "counting the copy revision", counted.Error());
        }

        copy.contentRevision = counted.Value();
        if (auto keyed = countKey(copy.contentRevision); !keyed) {
            return keyed;
        }

        if (!out.entities.TryAppend(frames.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        out.fields = Move(fields.Value());
        return Result<void>::Success();
    }

    if (bulk.read == nullptr) {
        return DuplicateFailed(original, "reading the body", ErrorCode::InvalidArgument);
    }

    auto bytes = bulk.read(bulk.user, original, body);
    if (!bytes) {
        return DuplicateFailed(original, "reading the body", bytes.Error());
    }

    Array<GraphNodeTableEntry> table(allocator);
    if (auto read = ReadGraphNodeTable(allocator, bytes.Value(), MakePrefabGraphLimits(), table);
        !read) {
        return DuplicateFailed(original, "reading the body node table", read.Error());
    }

    // 원본 노드마다 새 NodeGuid다(D1).
    Array<Guid> renamed(allocator);
    if (auto named = RenamePrefabCopyNodes(context.asset, info.View(), table.View(), renamed);
        !named) {
        return DuplicateFailed(original, "renaming the body nodes", named.Error());
    }

    Array<uint32> rootNodes(allocator);
    for (usize index = 0; index < table.Size(); ++index) {
        if (table[index].outer == 0 && !rootNodes.TryPushBack(static_cast<uint32>(index))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    Array<RootRef<Object>> held(allocator);
    if (!held.TryResize(rootNodes.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    PrefabBodyEncodeResult encoded(allocator);
    bool stale = false;
    // 다시 인코딩한 노드·본문 표가 원본과 어긋났다(D6 — 내부 불변식 위반).
    bool mismatch = false;
    ErrorCode error = ErrorCode::None;
    const char* step = "loading the body";
    {
        RegistryOptions options;
        options.names = registry.Names();
        ObjectRegistry temporary(allocator, context.types, PrefabDuplicateRegistryContext, options);
        const ObjectAccessContext access = temporary.OwnerAccess();
        {
            WorldBodyLoadOptions load;
            load.limits = MakePrefabGraphLimits();
            load.configuration = ClassDefaultsConfiguration::Editor;
            load.keepUnresolvedEventBindings = true;
            load.label = "Prefab body";
            auto stage = BeginWorldBody(allocator, temporary, context.types, access, bytes.Value(),
                                        WorldBodyTables{types.View(), subobjects.View()}, load);
            if (!stage) {
                error = stage.Error();
            } else if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
                error = valid.Error();
            } else {
                ConstructionContext transaction(temporary, access);
                Array<ObjectHandle> roots(allocator);
                DuplicateGuids guids(allocator);
                guids.info = info.View();
                guids.copy = context.asset;
                if (auto committed = CommitWorldBody(*stage.Value(), transaction, rootNodes.View(),
                                                     held.View(), {});
                    !committed) {
                    transaction.Rollback();
                    error = committed.Error();
                } else if (!roots.TryReserve(held.Size())) {
                    error = ErrorCode::OutOfMemory;
                } else if (auto indexed = guids.Build(stage.Value()->Nodes()); !indexed) {
                    error = indexed.Error();
                } else {
                    for (const RootRef<Object>& root : held) {
                        (void)roots.TryPushBack(root.Handle());
                    }

                    const PrefabNodeGuids lookup{&DuplicateGuids::Lookup, &guids};
                    const PrefabNodeGuids copyLookup{&DuplicateGuids::LookupCopy, &guids};
                    // 본문 SoftEntityId가 가리키는 중첩 Entity는 임시 Registry에 없다 — 저장 때
                    // 검사했으므로 다시 인코딩은 그 검사를 건너뛴다(행 자리는 본문에 이미 null).
                    PrefabNestedTargets trusted(allocator);
                    trusted.TrustSoftEntities();
                    const PrefabNestedTargets* nestedTargets =
                        composition.nested.IsEmpty() ? nullptr : &trusted;
                    step = "checking the content revision";
                    auto normalized = ComputePrefabNormalizedRevision(
                        allocator, temporary, context.types, access, roots.View(), lookup, original,
                        info.View(), composition, nullptr, nestedTargets);
                    if (!normalized) {
                        error = normalized.Error();
                    } else if (!(normalized.Value().contentRevision == revision)) {
                        stale = true;
                    } else {
                        PrefabCopyRemap remap{context.asset, frames.View()};
                        EntityRemapCallbacks callbacks;
                        callbacks.issue = &IssuePrefabCopyNode;
                        callbacks.deriveExpanded = &DerivePrefabCopyNested;
                        callbacks.user = &remap;
                        Array<EntityRemap> issued(allocator);
                        Array<uint32> numbers(allocator);
                        step = "remapping the body entities";
                        if (auto remapped =
                                RemapEntities(temporary, context.types, access,
                                              stage.Value()->Nodes(), callbacks, issued);
                            !remapped) {
                            error = remapped.Error();
                        } else {
                            step = "encoding the copy body";
                            if (auto encodedBody = EncodePrefabBody(
                                    allocator, temporary, context.types, access, roots.View(),
                                    copyLookup, encoded, nullptr, WorldBodySoftRewrite{softTable},
                                    nestedTargets);
                                !encodedBody) {
                                error = encodedBody.Error();
                            }
                        }

                        if (error == ErrorCode::None) {
                            step = "matching the copy nodes";
                            auto matched =
                                MatchPrefabCopyNodes(allocator, info.View(), renamed.View(),
                                                     encoded.nodeInfo.View(), numbers);
                            if (!matched) {
                                error = matched.Error();
                            } else if (!matched.Value() ||
                                       !SamePrefabCopyTables(encoded.description, types.View(),
                                                             subobjects.View())) {
                                mismatch = true;
                            }
                        }

                        if (error == ErrorCode::None && !mismatch) {
                            step = "remapping the copy fields";
                            if (auto rows = RenamePrefabCopyRows(
                                    allocator, info.View(), renamed.View(), numbers.View(),
                                    copy.aliases, copy.crossReferences);
                                !rows) {
                                error = rows.Error();
                            } else if (auto sets = RemapPrefabCopySets(
                                           allocator, copy.nested, issued.View(), locals.View());
                                       !sets) {
                                error = sets.Error();
                            } else if (!out.entities.TryAppend(issued.View())) {
                                error = ErrorCode::OutOfMemory;
                            }
                        }

                        if (error == ErrorCode::None && !mismatch) {
                            // self는 원본 id다 — 임시 객체의 자기 참조가 아직 원본을 가리키고
                            // 표지로 바뀌므로 사본 본문을 사본 id로 센 값과 같다(D6).
                            step = "counting the copy revision";
                            PrefabCountComposition counting(allocator);
                            auto countView = MakePrefabCountView(allocator, group, base, copy,
                                                                 pathAliases.View(), counting);
                            if (!countView) {
                                error = countView.Error();
                            } else if (auto counted = ComputePrefabNormalizedRevision(
                                           allocator, temporary, context.types, access,
                                           roots.View(), copyLookup, original,
                                           encoded.nodeInfo.View(), countView.Value(), nullptr,
                                           nestedTargets, softTable);
                                       !counted) {
                                error = counted.Error();
                            } else {
                                copy.contentRevision = counted.Value().contentRevision;
                            }
                        }
                    }
                }

                for (RootRef<Object>& root : held) {
                    root.Reset();
                }
            }
        }

        if (auto closed = temporary.Shutdown(access); !closed && error == ErrorCode::None) {
            error = closed.Error();
            step = "closing the temporary registry";
        }
    }

    if (error != ErrorCode::None) {
        return DuplicateFailed(original, step, error);
    }

    if (stale) {
        return DuplicateStale(original);
    }

    if (mismatch) {
        Log::Error(LogPrefabDuplicate,
                   "Prefab {Prefab} copy body does not keep the original nodes and body tables "
                   "after renaming its node ids",
                   original.value);
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    if (auto keyed = countKey(copy.contentRevision); !keyed) {
        return keyed;
    }

    // 원본 NodeGuid → 사본 NodeGuid다(G6 기록 nodes — 노드마다 하나).
    if (!out.nodes.TryReserve(info.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < info.Size(); ++index) {
        (void)out.nodes.TryPushBack(EntityRemap{info[index].node, renamed[index]});
    }

    algo::Sort(out.nodes.View(), &PrefabCopyRemapLess);
    out.body = body;
    out.hasBody = true;
    out.bytes = Move(encoded.bytes);
    copy.nodeInfo = Move(encoded.nodeInfo);
    out.fields = Move(fields.Value());
    return Result<void>::Success();
}

// 복제 sink의 bulk 읽기다(원본 패키지 — original은 sink가 안다).
Result<Span<const uint8>> ReadPrefabCopySinkBulk(void* user, AssetId,
                                                 const BulkDataRef& ref) noexcept {
    return static_cast<AssetDuplicateSink*>(user)->ReadBulk(ref);
}

// PrefabAsset 복제 hook이다(16.34.2절 D8): 복제 계산 결과를 sink에 쓴다(사본 bulk는 ReplaceBulk,
// 사본 칸은 ReplaceFields — 원본 패키지·메모리 칸은 바뀌지 않는다).
Result<void> DuplicatePrefab(const AssetTypeHookContext& context,
                             AssetDuplicateSink& sink) noexcept {
    PrefabCopyPlan plan(context.registry.ObjectAllocator());
    if (auto prepared =
            PreparePrefabCopy(context, PrefabCopyBulk{&ReadPrefabCopySinkBulk, &sink}, plan);
        !prepared) {
        return prepared;
    }

    if (plan.fields.Get() == nullptr) {
        return Result<void>::Success();
    }

    if (plan.hasBody) {
        if (auto replaced = sink.ReplaceBulk(plan.body, Move(plan.bytes)); !replaced) {
            return replaced;
        }
    }

    return sink.ReplaceFields(UniquePtr<AssetDuplicateFields>(Move(plan.fields)));
}

// 묶음의 원본 bulk 읽기다(user는 묶음 — 기록 hook에는 sink가 없다, 16.39.2절 G1).
Result<Span<const uint8>> ReadPrefabRecordBulk(void* user, AssetId original,
                                               const BulkDataRef& ref) noexcept {
    return static_cast<AssetDuplicateGroup*>(user)->ReadSourceBulk(original, ref);
}

// PrefabAsset 묶음 복제 기록 hook이다(16.39.2절 G6): 복제 hook과 같은 계산으로 노드·Entity 대응을
// 센다(쓰지 않는다). 오류: 모르는 kind NotFound, 묶음 없음 InvalidArgument(Error 로그), 복제 계산의
// 오류(Error 로그), 할당 실패.
Result<UniquePtr<AssetDuplicateRecord>>
MakePrefabDuplicateRecord(const AssetTypeHookContext& context, Guid kind) noexcept {
    using Out = UniquePtr<AssetDuplicateRecord>;
    if (!(kind == PrefabDuplicateRecordKind)) {
        return Result<Out>::Failure(ErrorCode::NotFound);
    }

    if (context.group == nullptr) {
        Log::Error(LogPrefabDuplicate,
                   "Prefab duplicate record for copy {Copy} was requested without a group",
                   context.asset.value);
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = context.registry.ObjectAllocator();
    PrefabCopyPlan plan(allocator);
    if (auto prepared =
            PreparePrefabCopy(context, PrefabCopyBulk{&ReadPrefabRecordBulk, context.group}, plan);
        !prepared) {
        // 묶음 Record는 hook 오류를 로그하지 않고 sink 진단도 없으므로 여기서 남긴다.
        Log::Error(LogPrefabDuplicate, "Prefab duplicate record for copy {Copy} failed: {Error}",
                   context.asset.value, ErrorCodeName(prepared.Error()));
        return Result<Out>::Failure(prepared.Error());
    }

    auto record = UniquePtr<PrefabDuplicateRecord>::TryMake(allocator, allocator);
    if (!record) {
        return Result<Out>::Failure(record.Error());
    }

    record.Value()->nodes = Move(plan.nodes);
    record.Value()->entities = Move(plan.entities);
    record.Value()->resolvedRevision = plan.resolvedRevision;
    return Result<Out>::Success(Out(Move(record.Value())));
}

} // namespace

Result<AssetTypeHookRegistration> RegisterPrefabAssetHooks(AssetTypeHookTable& table) noexcept {
    AssetTypeHooks hooks;
    hooks.tags = &PrefabTags;
    hooks.duplicate = &DuplicatePrefab;
    hooks.duplicateRecord = &MakePrefabDuplicateRecord;
    hooks.valueGraphRepresentative = true;
    return table.Register(GeneratedType<PrefabAsset>::Id(), hooks);
}

} // namespace rocks
