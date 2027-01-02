#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <ContentHashing/ContentHasher.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Guid.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabOverride.generated.h>
#include <Prefab/PrefabRevision.h>
#include <Prefab/PrefabVanished.h>
#include <PrefabEditor/PrefabApplyLayers.h>
#include <PrefabEditor/PrefabEditSession.h>
#include <PrefabEditor/PrefabOverrideMerge.h>
#include <World/World.h>
#include "PrefabApplyFinish.h"

// 프리팹 편집 열기·NodeGuid 세션이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.7절 PF3d,
// 13-Pf6eEditor.ko.md 15.29.10절 PF6e2).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabEditSession{"Prefab"};

Result<void> OpenFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset,
                      AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
    }

    return Result<void>::Failure(error);
}

// 아래 단계가 채운 진단을 넘긴다(error·asset이 비었으면 채운다).
Result<void> OpenForward(AssetDiagnostic* failure, ErrorCode error, AssetId asset) noexcept {
    if (failure != nullptr) {
        if (failure->error == ErrorCode::None) {
            failure->error = error;
        }

        if (failure->asset.IsNull()) {
            failure->asset = asset;
        }
    }

    return Result<void>::Failure(error);
}

// 열기가 남의 본문(중첩 배치·variant 기준) spawn에 실패한 원인 한 줄이다(Docs/Design/Prefab
// 16.41절 H5 — 본문 해석 원인 Error의 label에는 asset이 없다). what은 "nested prefab"·"variant
// base"다. 층 원형(추가 중첩을 붙인 원형)은 그래프마다 asset을 두지 않아 원인이 그 층일 수 있으므로
// 문구가 그것도 말한다(H5 한계).
void LogOpenSpawnFailed(AssetId asset, const char* what, AssetId other, ErrorCode error,
                        const AssetDiagnostic* failure) noexcept {
    const AssetDiagnosticCode code = failure != nullptr ? failure->code : AssetDiagnosticCode::None;
    Log::Error(LogPrefabEditSession,
               "Prefab {Prefab} could not be opened: its {What} {Other} (or one of its nested "
               "layers) could not be spawned ({Error}, {Code})",
               asset.value, StringView(what), other.value, ErrorCodeName(error),
               AssetDiagnosticName(code));
}

bool HasNestedInstance(const PrefabOverrideSet& set) noexcept {
    for (const PrefabAddedNode& node : set.added) {
        if (node.kind == PrefabAddedNodeKind::NestedInstance) {
            return true;
        }
    }

    return false;
}

// 행 대상 찾기 문맥이다(대상 주소 머리 = 연 중첩 NodeGuid — 15.29.10절 5).
struct RowTargets {
    PrefabWorld* prefabs = nullptr;
    // 연 Level의 레벨 인스턴스 Guid다(아니면 0 — PrefabInstanceKey가 instanceGuid 그대로).
    Guid levelInstance;
    AssetId asset{};
};

Result<ObjectHandle> ResolveRowTarget(const PrefabNodeAddress& target, void* user) noexcept {
    using Out = Result<ObjectHandle>;
    const RowTargets& context = *static_cast<const RowTargets*>(user);
    const Span<const Guid> path = target.instancePath.View();
    const PrefabInstanceId id = path.IsEmpty()
                                    ? PrefabInstanceId{}
                                    : context.prefabs->FindInstanceByGuid(
                                          PrefabInstanceKey(context.levelInstance, path[0]));
    if (!id.IsValid()) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} reference row targets {Node}, which is not under an opened "
                   "nested instance",
                   context.asset.value, target.node);
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto found = FindPrefabNode(*context.prefabs, id, path.Slice(1, path.Size() - 1), target.node);
    if (!found) {
        // 중첩 prefab에서 지운 노드다(놓기가 null과 PrefabReferenceToRemovedNode 진단으로 둔다).
        // 파괴 대기·파괴 요청 노드(Destroyed)도 지운 노드다(행 다시 잇기와 같다).
        if (found.Error() == ErrorCode::NotFound || found.Error() == ErrorCode::Destroyed) {
            return Out::Success(ObjectHandle{});
        }

        return Out::Failure(found.Error());
    }

    return found;
}

// apply 입력이 저장물 모양과 맞는지 본다(16.29.12절 PF7c2b 입력 검사 — 어긋나면 plan과 저장물이
// 다른 호출자 계약 위반이라 진단 없이 Error 로그와 InvalidArgument다).
Result<void> CheckApplyOpenShape(const PrefabApplyLayers& apply, const PrefabArchetypeInput& copied,
                                 AssetId asset) noexcept {
    auto contract = [&](const char* what) noexcept {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} apply input does not match the saved prefab: {What}",
                   asset.value, what);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };

    const bool variant = !copied.base.IsNull();
    if (apply.variant != variant) {
        return contract("the variant flag differs from the saved prefab");
    }

    if (apply.layers.IsEmpty() || !(apply.layers[0].head == Guid{}) ||
        apply.layers[0].nestedAdded != 0) {
        return contract("layer 0 is not the body layer");
    }

    if (!apply.crossFixes.IsEmpty() && IsEmptyPrefabOverrideSet(apply.layers[0].set)) {
        return contract("cross fixes are given without a body layer set");
    }

    if (variant) {
        if (apply.layers.Size() != 1 || !apply.crossFixes.IsEmpty()) {
            return contract("a variant has more than one layer or cross fixes");
        }

        return Result<void>::Success();
    }

    if (apply.layers[0].replaced) {
        return contract("the body layer of a non-variant is given a pre-subtracted set");
    }

    for (usize index = 1; index < apply.layers.Size(); ++index) {
        const PrefabApplyLayer& layer = apply.layers[index];
        if (layer.head == Guid{} ||
            (index > 1 && !GuidLess(apply.layers[index - 1].head, layer.head))) {
            return contract("nested layer heads are empty or not in ascending order");
        }

        bool saved = false;
        for (const PrefabPlacement& nested : copied.nested) {
            saved = saved || nested.instanceGuid == layer.head;
        }

        if (layer.nestedAdded == 0 && !saved) {
            return contract("a nested layer head is not a saved nested placement");
        }

        if (layer.nestedAdded != 0 && (saved || layer.prefab.IsNull())) {
            return contract("a new nested placement reuses a saved nested guid or has no prefab");
        }

        if (layer.nestedAdded != 0 && layer.replaced) {
            return contract("a new nested placement is given a pre-subtracted set");
        }
    }

    return Result<void>::Success();
}

// 미리 뺀 층이면 저장물 집합 saved가 미리 뺄 때의 집합과 같은지 본다(16.29.13절 — 다르면 미리 뺀
// 뒤 저장물이 바뀌었다). 미리 빼지 않은 층은 그대로 성공이다.
Result<void> CheckApplyReplacedBase(NamePool* names, const PrefabApplyLayer& layer,
                                    const PrefabOverrideSet& saved, AssetId asset) noexcept {
    if (!layer.replaced) {
        return Result<void>::Success();
    }

    if (names == nullptr) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} apply open needs a name pool to compare a pre-subtracted layer",
                   asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    ContentHasher hasher;
    if (auto hashed = HashPrefabOverrideSet(hasher, *names, saved); !hashed) {
        return hashed;
    }

    if (hasher.Finish() != layer.baseHash) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} changed after its apply layer was pre-subtracted; plan the "
                   "apply again",
                   asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

// 층 하나의 열기 집합 R을 out에 만든다(16.29.13절): 미리 뺀 층이면 O 대신 O'이고, 층 집합이 비면
// 병합 없이 그 집합이다.
Result<void> MakeApplyLayerSet(Allocator& allocator, TypeRegistry& types,
                               const PrefabArchetype& archetype, const PrefabOverrideSet& saved,
                               const PrefabApplyLayer& layer, PrefabOverrideSet& out,
                               Array<PrefabOverrideIssue>* issues) noexcept {
    const PrefabOverrideSet& stored = layer.replaced ? layer.base : saved;
    // 저장 집합은 옛 스키마 버전일 수 있다. Merge는 같은 타입의 버전이 다르면 거부하므로 먼저
    // 올린다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.2절 M1).
    PrefabOverrideSet migrated(out.addresses.GetAllocator());
    bool upgraded = false;
    if (!IsEmptyPrefabOverrideSet(stored)) {
        auto done = MigratePrefabOverrideSet(allocator, archetype, types, stored, false, migrated);
        if (!done) {
            return Result<void>::Failure(done.Error());
        }

        upgraded = done.Value();
    }

    const PrefabOverrideSet& base = upgraded ? migrated : stored;
    if (IsEmptyPrefabOverrideSet(layer.set)) {
        return CopyPrefabOverrideSet(base, out);
    }

    return MergePrefabOverrideSets(allocator, types, archetype, base, layer.set, out, issues);
}

// set의 NestedInstance 추가 항목을 주소와 함께 out 끝에 붙인다(variant 층 원형 재료 — out은 원형
// 칸 없는 집합이다. NestedInstance는 늘 최상위라 부모 번호가 없다).
Result<void> AppendApplyNestedInstances(const PrefabOverrideSet& set,
                                        PrefabOverrideSet& out) noexcept {
    Allocator& allocator = out.added.GetAllocator();
    for (usize index = 0; index < set.added.Size(); ++index) {
        if (set.added[index].kind != PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        PrefabNodeAddress address(allocator);
        PrefabAddedNode node(allocator);
        if (!GeneratedType<PrefabNodeAddress>::CopyValue(
                address, set.addresses[set.archetypeNodes + index], allocator) ||
            !GeneratedType<PrefabAddedNode>::CopyValue(node, set.added[index], allocator) ||
            !out.addresses.TryPushBack(Move(address)) || !out.added.TryPushBack(Move(node))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 행 경로의 필드 열과 값 항목 경로가 접두로 겹치는가(어느 쪽이든, 같음 포함 — 16.29.12절 저장 행
// 거르기).
bool ApplyOpenFieldsOverlap(Span<const LevelExpandedReferenceStep> row,
                            Span<const Guid> value) noexcept {
    const usize common = row.Size() < value.Size() ? row.Size() : value.Size();
    for (usize step = 0; step < common; ++step) {
        if (!(row[step].field == value[step])) {
            return false;
        }
    }

    return true;
}

// 본문 apply 행 목록을 out에 만든다(16.29.12절 PF7c2b 본문): 저장 행 가운데 본문 집합이 덮는
// 자리(지운 노드가 referrer, 또는 그 노드 값 항목 필드 열과 접두로 겹치는 행 경로)는 거르고, 교차
// 고침을 실효 노드 번호 referrer 행으로 뒤에 붙인다. 본문 집합 원형 칸은 경로가 비고 body 노드여야
// 한다(계약 위반 InvalidArgument — 놓기의 고아 진단까지 가지 않는다).
Result<void> BuildApplyOpenRows(Allocator& allocator, const PrefabArchetype& body,
                                const PrefabOverrideSet& set, Span<const PrefabApplyCrossFix> fixes,
                                Span<const PrefabCrossReference> saved,
                                Array<PrefabCrossReference>& out, AssetId asset) noexcept {
    auto contract = [&](const char* what) noexcept {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} apply body layer does not fit the saved body: {What}",
                   asset.value, what);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    };

    const usize nodeCount = body.NodeInfo().Size();
    // 원형 칸(0부터) → 본문 노드 번호다.
    Array<uint32> nodeOf(allocator);
    Array<uint8> removed(allocator);
    if (!nodeOf.TryResize(set.archetypeNodes) || !removed.TryResize(nodeCount) ||
        !out.TryReserve(saved.Size() + fixes.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (usize slot = 0; slot < set.archetypeNodes; ++slot) {
        const PrefabNodeAddress& address = set.addresses[slot];
        if (!address.instancePath.IsEmpty()) {
            return contract("an archetype slot has a nested path");
        }

        auto found = body.FindNode(address.node);
        if (!found) {
            return contract("an archetype slot is not a body node");
        }

        nodeOf[slot] = found.Value();
    }

    for (const uint32 address : set.removed) {
        if (address == 0 || address > set.archetypeNodes) {
            return contract("a removal is not an archetype slot");
        }

        removed[nodeOf[address - 1]] = 1;
    }

    usize dropped = 0;
    for (const PrefabCrossReference& row : saved) {
        bool covered = row.referrer < nodeCount && removed[row.referrer] != 0;
        for (usize index = 0; !covered && index < set.values.Size(); ++index) {
            const PrefabValueOverride& value = set.values[index];
            if (value.address != 0 && value.address <= set.archetypeNodes &&
                nodeOf[value.address - 1] == row.referrer) {
                covered = ApplyOpenFieldsOverlap(row.path.View(), value.path.View());
            }
        }

        if (covered) {
            ++dropped;
            continue;
        }

        PrefabCrossReference copy(allocator);
        if (!GeneratedType<PrefabCrossReference>::CopyValue(copy, row, allocator) ||
            !out.TryPushBack(Move(copy))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    for (const PrefabApplyCrossFix& fix : fixes) {
        if (fix.referrer == 0 || fix.referrer > set.addresses.Size()) {
            return contract("a cross fix referrer is outside the body layer set");
        }

        PrefabCrossReference row(allocator);
        row.referrer =
            fix.referrer <= set.archetypeNodes
                ? nodeOf[fix.referrer - 1]
                : static_cast<uint32>(nodeCount + (fix.referrer - set.archetypeNodes - 1));
        if (!row.path.TryAppend(fix.path.View()) ||
            !GeneratedType<PrefabNodeAddress>::CopyValue(row.target, fix.target, allocator) ||
            !out.TryPushBack(Move(row))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (dropped != 0) {
        Log::Debug(LogPrefabEditSession,
                   "Prefab {Prefab} apply open dropped {Count} saved reference rows that the body "
                   "layer overrides",
                   asset.value, dropped);
    }

    return Result<void>::Success();
}

} // namespace

// 세션 내부 칸에 닿는 열기 함수들의 문이다.
struct PrefabEditOpenAccess {
    // archetype(구성 칸 없는 본문 원형)을 놓고 out의 대응표·Actor 목록을 채운다(out을 비우지 않고
    // asset도 두지 않는다 — 부르는 쪽 몫). 할당은 놓기 전에 끝낸다. options의 집합이 지운 노드와
    // 만들지 않은 추가 노드(null handle)는 대응표에 넣지 않고, 추가 Component(root가 아닌 추가
    // Object 노드)는 handle → NodeGuid를 넣는다(다시 저장해도 NodeGuid가 그대로 — 16.29.12절).
    // options.added는 PlacePrefabArchetype처럼 들어올 때 비우고 성공할 때만 채운다.
    static Result<void> PlaceBody(PrefabWorld& prefabs,
                                  const SharedPtr<const PrefabArchetype>& archetype,
                                  ObjectHandle level, PrefabEditSession& out,
                                  const PrefabPlaceOptions& options,
                                  AssetDiagnostic* failure) noexcept {
        if (options.added != nullptr) {
            options.added->Clear();
        }

        const AssetId asset = archetype ? archetype->Asset() : AssetId{};
        // 대응표 대상은 선언 subobject가 아니고 root가 아닌 노드다 — World 본문에서 root ⇔ Actor라
        // (저장이 Outer 없는 Actor만 root로 받고 World에는 Actor 아래 Actor가 없다) 저장이
        // NodeGuid를 묻는 노드와 같다.
        const usize nodeCount = archetype ? archetype->NodeInfo().Size() : 0;
        Array<ObjectHandle> nodes(prefabs.GetAllocator());
        Array<uint8> isRoot(prefabs.GetAllocator());
        Array<PrefabSpawnedNode> added(prefabs.GetAllocator());
        if (!nodes.TryResize(nodeCount) || !isRoot.TryResize(nodeCount)) {
            return OpenFail(failure, ErrorCode::OutOfMemory, asset);
        }

        const PrefabOverrideSet* set = options.overrides;
        const auto addedComponent = [&](usize index) noexcept {
            const PrefabAddedNode& node = set->added[index];
            return node.kind == PrefabAddedNodeKind::Object && node.parent != 0;
        };
        if (archetype) {
            for (const uint32 at : archetype->Roots()) {
                if (at < nodeCount) {
                    isRoot[at] = 1;
                }
            }

            usize mapped = 0;
            const Span<const PrefabNodeInfo> info = archetype->NodeInfo();
            for (usize index = 0; index < nodeCount; ++index) {
                if (info[index].kind == PrefabNodeKind::Object && isRoot[index] == 0) {
                    ++mapped;
                }
            }

            usize addedRoots = 0;
            for (usize index = 0; set != nullptr && index < set->added.Size(); ++index) {
                if (addedComponent(index)) {
                    ++mapped;
                } else if (set->added[index].kind == PrefabAddedNodeKind::Object) {
                    ++addedRoots;
                }
            }

            if (!out.nodes_.Reserve(out.nodes_.Count() + mapped) ||
                !out.actors_.TryReserve(out.actors_.Size() + archetype->Roots().Size() +
                                        addedRoots)) {
                return OpenFail(failure, ErrorCode::OutOfMemory, asset);
            }
        }

        PrefabPlaceOptions place = options;
        place.added = set != nullptr ? &added : nullptr;
        auto placed =
            PlacePrefabArchetype(prefabs, archetype, level, nodes.View(), failure, &place);
        if (!placed) {
            return Result<void>::Failure(placed.Error());
        }

        // 용량을 확보했으므로 아래는 실패하지 않는다.
        const Span<const PrefabNodeInfo> info = archetype->NodeInfo();
        for (usize index = 0; index < nodeCount; ++index) {
            if (info[index].kind == PrefabNodeKind::Object && isRoot[index] == 0 &&
                !nodes[index].IsNull()) {
                (void)out.nodes_.Insert(nodes[index], info[index].node);
            }
        }

        for (usize index = 0; index < added.Size(); ++index) {
            if (addedComponent(index) && !added[index].handle.IsNull()) {
                (void)out.nodes_.Insert(added[index].handle, added[index].node);
            }
        }

        (void)out.actors_.TryAppend(placed.Value().actors.View());
        // 형이 바뀐 저장 필드 수다(16.41절 H6 — SkipAndReport 놓기만 0이 아닐 수 있다).
        out.retypedFields_ = placed.Value().retypedFields;
        if (options.added != nullptr) {
            *options.added = Move(added);
        }

        return Result<void>::Success();
    }

    // 이미 spawn한 중첩 인스턴스의 살아 있는 Actor를 파괴 요청한다(열기 실패 정리 — 15.29.4 4).
    static void DestroyNested(PrefabWorld& prefabs, const PrefabEditSession& out,
                              AssetId asset) noexcept {
        World& world = prefabs.GetWorld();
        for (const PrefabInstanceId id : out.nested_) {
            const PrefabInstanceRecord* record = prefabs.FindInstance(id);
            if (record == nullptr) {
                continue;
            }

            for (const ObjectHandle actor : record->actors) {
                if (world.IsPendingDestroy(actor)) {
                    continue;
                }

                if (auto destroyed = world.DestroyActor(actor); !destroyed) {
                    Log::Error(LogPrefabEditSession,
                               "Prefab {Prefab} open failed and could not destroy a nested "
                               "instance actor: {Error}",
                               asset.value, ErrorCodeName(destroyed.Error()));
                }
            }
        }
    }

    static Result<void> OpenVariant(const PrefabEditOpenInput& input,
                                    const PrefabArchetypeInput& copied, PrefabEditSession& out,
                                    AssetDiagnostic* failure) noexcept;

    // apply 중첩 층을 spawn 전에 준비한다(16.29.12절 PF7c2b): 저장 중첩 층은 copied.nested[i]의
    // overrides를 R_i = Merge(O_i, S_i)로 바꾸고, 새 중첩 배치 층은 배치를 만들어 원형을 공급받고
    // (baseRevision) added에 head 순으로 담는다.
    static Result<void> PrepareApplyNested(const PrefabEditOpenInput& input,
                                           PrefabArchetypeInput& copied,
                                           Array<PrefabPlacement>& added,
                                           AssetDiagnostic* failure) noexcept;

    static Result<void> OpenAsset(const PrefabEditOpenInput& input, PrefabEditSession& out,
                                  AssetDiagnostic* failure) noexcept;
};

// variant 편집 인스턴스를 연다(15.29.10절 PF6e2b — 기준 원형 공급, 추적 spawn, 세션 variant·base).
// 실패하면 World에 아무것도 남지 않는다(spawn은 편입 전 실패를 되돌린다).
Result<void> PrefabEditOpenAccess::OpenVariant(const PrefabEditOpenInput& input,
                                               const PrefabArchetypeInput& copied,
                                               PrefabEditSession& out,
                                               AssetDiagnostic* failure) noexcept {
    const AssetId asset = input.asset;
    const AssetId base = copied.base;
    PrefabLevelPlacements& placements = *input.placements;
    const PrefabPlacementArchetypes& archetypes = placements.Archetypes();
    auto source = archetypes.resolve(base, failure, archetypes.user);
    if (!source) {
        Log::Error(
            LogPrefabEditSession,
            "Prefab {Prefab} variant could not get the archetype of its base {Base}: {Error}",
            asset.value, base.value, ErrorCodeName(source.Error()));
        return OpenForward(failure, source.Error(), asset);
    }

    const SharedPtr<const PrefabArchetype>& archetype = source.Value().archetype;
    const AssetLease& lease = source.Value().lease;
    if (archetype.Get() == nullptr || archetype->Asset() != base ||
        (lease.IsValid() && lease.Asset() != base)) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} variant was supplied no archetype or another asset's archetype "
                   "for its base {Base}",
                   asset.value, base.value);
        return OpenFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // apply면 R = Merge(V, S_V)로 연다(16.29.12절 PF7c2b). 병합 층 원형은 기준 Q 위에 V와 S_V의
    // 추가 중첩을 함께 붙인 것이다 — S_V 원형 칸이 인스턴스가 더한 G 층 노드를 가리킬 수 있다.
    PrefabWorld& prefabs = placements.Prefabs();
    Allocator& allocator = prefabs.GetAllocator();
    PrefabOverrideSet merged(allocator);
    if (input.apply != nullptr) {
        const PrefabApplyLayer& body = input.apply->layers[0];
        if (auto same = CheckApplyReplacedBase(prefabs.GetWorld().Objects().Names(), body,
                                               copied.overrides, asset);
            !same) {
            return OpenFail(failure, same.Error(), asset);
        }

        const PrefabOverrideSet& saved = body.replaced ? body.base : copied.overrides;
        PrefabOverrideSet nestedOnly(allocator);
        if (auto collected = AppendApplyNestedInstances(saved, nestedOnly); !collected) {
            return OpenFail(failure, collected.Error(), asset);
        }

        if (auto collected = AppendApplyNestedInstances(input.apply->layers[0].set, nestedOnly);
            !collected) {
            return OpenFail(failure, collected.Error(), asset);
        }

        SharedPtr<const PrefabArchetype> layer = archetype;
        if (!nestedOnly.added.IsEmpty()) {
            auto made =
                MakePlacementLayeredArchetype(placements, archetype, nestedOnly, nullptr, failure);
            if (!made) {
                // 층 계약·뼈대·깊이 실패는 variant 몫이다(아래 spawn 층 원형과 같은 귀속).
                if (failure != nullptr && failure->asset == archetype->Asset()) {
                    failure->asset = asset;
                }

                return OpenForward(failure, made.Error(), asset);
            }

            layer = Move(made.Value());
        }

        if (auto mergedOk = MakeApplyLayerSet(allocator, prefabs.GetWorld().Objects().Types(),
                                              *layer, copied.overrides, body, merged, input.issues);
            !mergedOk) {
            return OpenFail(failure, mergedOk.Error(), asset);
        }
    }

    const PrefabOverrideSet& overrides = input.apply != nullptr ? merged : copied.overrides;
    SpawnPrefabParams params;
    params.level = input.level;
    params.instanceGuid = PrefabVariantEditGuid(asset);
    params.tracked = true;
    params.overrides = IsEmptyPrefabOverrideSet(overrides) ? nullptr : &overrides;
    params.issues = input.issues;
    // variant overrides는 인스턴스 밖 Entity를 가리킬 수 없다 — 지운 기준 노드를 가리키던 값은
    // 펼치기처럼 비우고 진단한다.
    params.clearUnmatchedEntities = true;

    // 추가 중첩이 있으면 기준 위에 층을 붙인 층 원형으로 spawn한다(15.29.15절).
    SharedPtr<const PrefabArchetype> layered;
    if (HasNestedInstance(overrides)) {
        auto made =
            MakePlacementLayeredArchetype(placements, archetype, overrides, nullptr, failure);
        if (!made) {
            // 층 계약·뼈대·깊이 실패는 그 집합을 가진 variant 몫이다(게임 펼침과 같은 귀속 —
            // 15.29.19절). G 공급 실패는 G prefab 귀속 그대로 둔다.
            if (failure != nullptr && failure->asset == archetype->Asset()) {
                failure->asset = asset;
            }

            return OpenForward(failure, made.Error(), asset);
        }

        layered = Move(made.Value());
    }

    auto spawned = layered ? SpawnPrefabArchetype(prefabs, layered, params, {}, nullptr, failure)
                   : lease.IsValid()
                       ? SpawnPrefab(prefabs, lease, params, failure)
                       : SpawnPrefabArchetype(prefabs, archetype, params, {}, nullptr, failure);
    if (!spawned) {
        LogOpenSpawnFailed(asset, "variant base", archetype->Asset(), spawned.Error(), failure);
        return OpenForward(failure, spawned.Error(), asset);
    }

    if (!spawned.Value().instance.IsValid()) {
        return OpenFail(failure, ErrorCode::InvalidArgument, asset);
    }

    out.variant_ = spawned.Value().instance;
    out.base_ = base;
    out.asset_ = asset;
    return Result<void>::Success();
}

Result<void> PrefabEditOpenAccess::PrepareApplyNested(const PrefabEditOpenInput& input,
                                                      PrefabArchetypeInput& copied,
                                                      Array<PrefabPlacement>& added,
                                                      AssetDiagnostic* failure) noexcept {
    const AssetId asset = input.asset;
    PrefabLevelPlacements& placements = *input.placements;
    PrefabWorld& prefabs = placements.Prefabs();
    Allocator& allocator = prefabs.GetAllocator();
    TypeRegistry& types = prefabs.GetWorld().Objects().Types();
    const PrefabApplyLayers& apply = *input.apply;
    for (usize index = 1; index < apply.layers.Size(); ++index) {
        const PrefabApplyLayer& layer = apply.layers[index];
        if (layer.nestedAdded != 0) {
            // 새 중첩 배치: instanceGuid = G NodeGuid, baseRevision = 공급 원형의 revision(spawn이
            // 대조하는 값이라 PrefabPlacementRevisionChanged가 나지 않는다).
            PrefabPlacement placement(allocator);
            placement.instanceGuid = layer.head;
            placement.prefab.asset = layer.prefab;
            placement.transform = layer.transform;
            if (auto copiedSet = CopyPrefabOverrideSet(layer.set, placement.overrides);
                !copiedSet) {
                return OpenFail(failure, copiedSet.Error(), asset);
            }

            auto resolved = ResolvePrefabPlacement(placements, placement, failure);
            if (!resolved) {
                return OpenForward(failure, resolved.Error(), asset);
            }

            placement.baseRevision = resolved.Value().source.archetype->ResolvedRevision();
            if (!added.TryPushBack(Move(placement))) {
                return OpenFail(failure, ErrorCode::OutOfMemory, asset);
            }

            continue;
        }

        // 저장 중첩 층(CheckApplyOpenShape가 머리가 저장 중첩임을 봤다): 층 원형은 공급 원형이고,
        // O_i에 추가 중첩이 있으면 그 층 원형이다(ResolvePrefabPlacement — spawn과 같은 길).
        PrefabPlacement* saved = nullptr;
        for (PrefabPlacement& nested : copied.nested) {
            if (nested.instanceGuid == layer.head) {
                saved = &nested;
            }
        }

        if (auto same = CheckApplyReplacedBase(prefabs.GetWorld().Objects().Names(), layer,
                                               saved->overrides, asset);
            !same) {
            return OpenFail(failure, same.Error(), asset);
        }

        // 미리 뺀 층은 O 대신 O'이다 — 층 원형도 O'로 푼다(O'이 뺀 추가 중첩이 원형에 남지 않게).
        if (layer.replaced) {
            PrefabOverrideSet replaced(allocator);
            if (auto copiedBase = CopyPrefabOverrideSet(layer.base, replaced); !copiedBase) {
                return OpenFail(failure, copiedBase.Error(), asset);
            }

            saved->overrides = Move(replaced);
            if (IsEmptyPrefabOverrideSet(layer.set)) {
                continue;
            }
        }

        auto resolved = ResolvePrefabPlacement(placements, *saved, failure);
        if (!resolved) {
            return OpenForward(failure, resolved.Error(), asset);
        }

        // 저장 O_i는 옛 스키마 버전일 수 있고 수집 S_i는 지금 버전이다. Merge는 같은 타입의 버전이
        // 다르면 거부하므로 O_i를 그 원형(O_i로 푼 원형)으로 먼저 올린다(Docs/Design/Prefab/
        // 28-Pf7gOverrideMigration.ko.md 16.36.2절 M8).
        const PrefabArchetype& nestedArchetype = *resolved.Value().Spawned();
        PrefabOverrideSet upgraded(allocator);
        auto migrated = MigratePrefabOverrideSet(allocator, nestedArchetype, types,
                                                 saved->overrides, false, upgraded);
        if (!migrated) {
            return OpenFail(failure, migrated.Error(), asset);
        }

        if (migrated.Value()) {
            saved->overrides = Move(upgraded);
        }

        PrefabOverrideSet merged(allocator);
        if (auto made = MergePrefabOverrideSets(allocator, types, nestedArchetype, saved->overrides,
                                                layer.set, merged, input.issues);
            !made) {
            return OpenFail(failure, made.Error(), asset);
        }

        saved->overrides = Move(merged);
    }

    return Result<void>::Success();
}

Result<void> PrefabEditOpenAccess::OpenAsset(const PrefabEditOpenInput& input,
                                             PrefabEditSession& out,
                                             AssetDiagnostic* failure) noexcept {
    const AssetId asset = input.asset;
    if (input.set == nullptr || input.placements == nullptr || asset.IsNull() ||
        input.level.IsNull()) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} open needs a package set, placements, an asset and a level",
                   asset.value);
        return OpenFail(failure, ErrorCode::InvalidArgument, asset);
    }

    // SkipAndReport는 사용자 편집 열기만 준다(16.41절 H1): Apply·Make variant 열기가 받으면
    // 기본값이 저장될 수 있으므로 거부한다.
    if (input.retypedField == RetypedFieldPolicy::SkipAndReport &&
        (input.apply != nullptr || !input.variantBase.IsNull())) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} cannot be opened for apply or make variant with stored fields "
                   "of a changed type reset to defaults",
                   asset.value);
        return OpenFail(failure, ErrorCode::InvalidArgument, asset);
    }

    EditorPackageSet& set = *input.set;
    PrefabLevelPlacements& placements = *input.placements;
    PrefabWorld& prefabs = placements.Prefabs();
    World& world = prefabs.GetWorld();
    Allocator& allocator = prefabs.GetAllocator();

    // 편집 World·편집기 구성만 연다(Cooked 해석은 EditorOnly 칸을 빼서 다시 저장하면 잃는다).
    // 중첩·variant spawn 전에 본다(놓기 가드만으로는 중첩만 있는 prefab이 지나가고, 본문이 있으면
    // 중첩을 만든 뒤 거부해 파괴 대기만 남긴다).
    if (world.Kind() != WorldKind::Editor ||
        prefabs.Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabEditSession,
                   "Prefab {Prefab} opens for editing only in an editor world with the editor "
                   "configuration",
                   asset.value);
        return OpenFail(failure, ErrorCode::Unsupported, asset);
    }

    // 1. 패키지와 대표 PrefabAsset(빌린 동안 모양 검사와 입력 복사).
    ObjectHandle package;
    if (const EditorPackageInfo* info = set.Find(asset)) {
        package = info->package;
    } else {
        auto opened = set.Open(asset, nullptr, failure);
        if (!opened) {
            return OpenForward(failure, opened.Error(), asset);
        }

        package = opened.Value();
    }

    PrefabArchetypeInput copied(allocator);
    {
        ObjectRegistry& registry = set.Registry();
        const ObjectAccessContext access = set.Access();
        auto representative = registry.FindChild(access, package, StringView());
        if (!representative) {
            Log::Error(LogPrefabEditSession,
                       "Prefab {Prefab} package has no representative object: {Error}", asset.value,
                       ErrorCodeName(representative.Error()));
            return OpenFail(failure, representative.Error(), asset);
        }

        auto owner = registry.Resolve<Package>(access, package);
        if (!owner) {
            Log::Error(LogPrefabEditSession, "Prefab {Prefab} package could not be read: {Error}",
                       asset.value, ErrorCodeName(owner.Error()));
            return OpenFail(failure, owner.Error(), asset);
        }

        auto borrowed = registry.Resolve<PrefabAsset>(access, representative.Value());
        if (!borrowed) {
            if (borrowed.Error() == ErrorCode::TypeMismatch) {
                Log::Error(LogPrefabEditSession,
                           "Asset {Asset} is not a prefab; it cannot be opened for prefab editing",
                           asset.value);
                return OpenFail(failure, ErrorCode::TypeMismatch, asset,
                                AssetDiagnosticCode::TypeMismatch);
            }

            return OpenFail(failure, borrowed.Error(), asset);
        }

        auto ownerPointer = owner.Value().Get();
        if (!ownerPointer) {
            return OpenFail(failure, ownerPointer.Error(), asset);
        }

        auto assetPointer = borrowed.Value().Get();
        if (!assetPointer) {
            return OpenFail(failure, assetPointer.Error(), asset);
        }

        const PrefabAsset& value = *assetPointer.Value();
        if (input.variantBase.IsNull()) {
            if (auto valid = ValidatePrefabComposition(allocator, value,
                                                       PrefabOverrideSource::Loaded, failure);
                !valid) {
                Log::Error(LogPrefabEditSession,
                           "Prefab {Prefab} package is not a valid prefab composition: {Error}",
                           asset.value, ErrorCodeName(valid.Error()));
                return OpenForward(failure, valid.Error(), asset);
            }
        } else if (input.variantBase == asset || !prefab_editor_detail::IsEmptyPrefabAsset(value)) {
            // 새 variant 열기(16.30.1절 D4)는 Create만 한 빈 prefab만 받는다. 빈 prefab은 저장 구성
            // 규칙(본문 또는 중첩)을 아직 지나지 않으므로 구성 검사 대신 이 빈 판정을 한다(저장이
            // 최종 구성을 다시 본다).
            Log::Error(LogPrefabEditSession,
                       "Prefab {Prefab} cannot be opened as a new variant of {Base}: it is not a "
                       "new empty prefab, or it is the base itself",
                       asset.value, input.variantBase.value);
            return OpenFail(failure, ErrorCode::InvalidArgument, asset);
        }

        if (auto made = CopyPrefabArchetypeInput(*ownerPointer.Value(), value, asset, ContentHash{},
                                                 copied, failure);
            !made) {
            return OpenForward(failure, made.Error(), asset);
        }
    }

    // 클래스에서 사라진 선언 부분을 뺀 본문으로 연다. 그대로 저장하면 그 부분이 파일에서도 없어진다
    // (Docs/Design/Prefab/39-VanishedSubobjects.ko.md 16.46.6절).
    if (auto refreshed = RefreshVanishedPrefabInput(allocator, world.Objects().Types(),
                                                    ClassDefaultsConfiguration::Editor,
                                                    world.Objects().Names(), copied, failure);
        !refreshed) {
        return OpenForward(failure, refreshed.Error(), asset);
    }

    // 새 variant 열기: 빈 prefab을 그 기준의 빈 variant로 연다.
    if (!input.variantBase.IsNull()) {
        copied.base = input.variantBase;
    }

    // 2. apply 입력 모양(16.29.12절 PF7c2b — 아무것도 spawn하기 전에).
    const PrefabApplyLayers* apply = input.apply;
    if (apply != nullptr) {
        if (auto shaped = CheckApplyOpenShape(*apply, copied, asset); !shaped) {
            return OpenFail(failure, shaped.Error(), asset);
        }
    }

    // 3. 추가 중첩(층 인스턴스)은 층 원형으로 연다(15.29.15절 — variant는 OpenVariant, 중첩은
    // SpawnPrefabPlacement가 만든다). variant(본문·nested 없음 — 모양 규칙): 기준 원형을 이
    // prefab의 overrides(apply면 병합 R)로 추적 spawn한다.
    if (!copied.base.IsNull()) {
        return OpenVariant(input, copied, out, failure);
    }

    auto levelInstance = world.GetLevelInstanceGuid(input.level);
    if (!levelInstance) {
        return OpenFail(failure, levelInstance.Error(), asset);
    }

    // 4. spawn 전 준비(apply면 병합 먼저 — 16.29.12절): 중첩 병합·새 중첩 배치, 본문 원형 해석,
    // 본문 칸 검사와 행 목록. 실패해도 World에 아무것도 없다.
    Array<PrefabPlacement> addedNested(allocator);
    if (apply != nullptr) {
        if (auto prepared = PrepareApplyNested(input, copied, addedNested, failure); !prepared) {
            return Result<void>::Failure(prepared.Error());
        }
    }

    // 본문 층 집합이다(비면 null). 본문 byte가 없어도 집합이 Actor를 더하면 놓는다.
    const PrefabOverrideSet* bodySet =
        apply != nullptr && !IsEmptyPrefabOverrideSet(apply->layers[0].set) ? &apply->layers[0].set
                                                                            : nullptr;
    SharedPtr<const PrefabArchetype> bodyArchetype;
    Array<PrefabCrossReference> applyRows(allocator);
    if (copied.objectCount != 0 || bodySet != nullptr) {
        // 구성 칸을 뺀 본문만의 평범한 해석이다(캐시하지 않는다).
        PrefabArchetypeInput body(allocator);
        body.asset = asset;
        body.contentRevision = copied.contentRevision;
        body.objectCount = copied.objectCount;
        body.body = Move(copied.body);
        body.nodeInfo = Move(copied.nodeInfo);
        body.bodyTypes = Move(copied.bodyTypes);
        body.bodySubobjects = Move(copied.bodySubobjects);
        body.refresh = Move(copied.refresh);
        TypeRegistry& types = world.Objects().Types();
        auto key = ComputePrefabResolvedRevision(
            allocator, types, ClassDefaultsConfiguration::Editor,
            PrefabResolveKeyInput{body.contentRevision, body.objectCount, body.bodyTypes.View(),
                                  body.bodySubobjects.View()});
        if (!key) {
            return OpenForward(failure, key.Error(), asset);
        }

        body.resolvedRevision = key.Value();
        auto archetype = ResolvePrefabArchetype(
            allocator, types, ClassDefaultsConfiguration::Editor, Move(body), failure);
        if (!archetype) {
            return OpenForward(failure, archetype.Error(), asset);
        }

        bodyArchetype = Move(archetype.Value());
        if (apply != nullptr) {
            if (auto rows = BuildApplyOpenRows(allocator, *bodyArchetype, apply->layers[0].set,
                                               apply->crossFixes.View(),
                                               copied.crossReferences.View(), applyRows, asset);
                !rows) {
                return OpenFail(failure, rows.Error(), asset);
            }
        }
    }

    // 저장물 주소 별칭을 세션에 복사한다(16.32.6절 — 다시 저장해도 지난 풀기의 별칭이 남는다).
    Array<PrefabNodeAlias> aliases(out.aliases_.GetAllocator());
    Array<PrefabPathAlias> pathAliases(out.pathAliases_.GetAllocator());
    if (!out.nested_.TryReserve(copied.nested.Size() + addedNested.Size()) ||
        !aliases.TryReserve(copied.aliases.Size()) ||
        !pathAliases.TryReserve(copied.pathAliases.Size())) {
        return OpenFail(failure, ErrorCode::OutOfMemory, asset);
    }

    for (const PrefabPathAlias& alias : copied.pathAliases) {
        PrefabPathAlias copy(pathAliases.GetAllocator());
        if (auto made =
                GeneratedType<PrefabPathAlias>::CopyValue(copy, alias, pathAliases.GetAllocator());
            !made) {
            return OpenFail(failure, made.Error(), asset);
        }

        (void)pathAliases.TryPushBack(Move(copy));
    }

    for (const PrefabNodeAlias& alias : copied.aliases) {
        PrefabNodeAlias copy(aliases.GetAllocator());
        if (auto made =
                GeneratedType<PrefabNodeAlias>::CopyValue(copy, alias, aliases.GetAllocator());
            !made) {
            return OpenFail(failure, made.Error(), asset);
        }

        (void)aliases.TryPushBack(Move(copy));
    }

    auto fail = [&](ErrorCode error) noexcept {
        DestroyNested(prefabs, out, asset);
        out.Clear();
        return OpenForward(failure, error, asset);
    };

    // 5. 중첩 추적 spawn(저장 순서 — instanceGuid 순), 그다음 새 중첩 배치(head 순 — 저장은
    // instanceGuid 순으로 다시 모은다).
    for (const PrefabPlacement& nested : copied.nested) {
        auto spawned = SpawnPrefabPlacement(placements, input.level, nested, input.issues, failure);
        if (!spawned) {
            LogOpenSpawnFailed(asset, "nested prefab", nested.prefab.asset, spawned.Error(),
                               failure);
            return fail(spawned.Error());
        }

        (void)out.nested_.TryPushBack(spawned.Value());
    }

    for (const PrefabPlacement& nested : addedNested) {
        auto spawned = SpawnPrefabPlacement(placements, input.level, nested, input.issues, failure);
        if (!spawned) {
            LogOpenSpawnFailed(asset, "nested prefab", nested.prefab.asset, spawned.Error(),
                               failure);
            return fail(spawned.Error());
        }

        (void)out.nested_.TryPushBack(spawned.Value());
    }

    // 6. 본문 놓기와 행 채우기(apply면 본문 층 집합 적용, 거른 저장 행 + 교차 고침 행).
    if (bodyArchetype) {
        RowTargets targets{&prefabs, levelInstance.Value(), asset};
        PrefabPlaceReferences references;
        references.rows = apply != nullptr ? applyRows.View() : copied.crossReferences.View();
        references.resolve = &ResolveRowTarget;
        references.user = &targets;
        references.issues = input.issues;
        PrefabPlaceOptions options;
        options.overrides = bodySet;
        options.issues = input.issues;
        options.references = &references;
        // 자기 본문만 호출자가 고른 정책이다(16.41절 H1 — Apply·Make variant는 Reject).
        options.retypedField = input.retypedField;
        if (auto placed = PlaceBody(prefabs, bodyArchetype, input.level, out, options, failure);
            !placed) {
            return fail(placed.Error());
        }
    }

    // 형이 바뀐 값을 클래스 기본값으로 읽었다 — 저장하면 옛 값을 잃으므로 읽기 전용이다(16.41절
    // H2). 패키지가 열려 있는 동안 계속된다(닫기는 호출자 몫 — H9).
    if (out.retypedFields_ != 0) {
        // 패키지는 1단계에서 열었으므로 실패하지 않지만, 실패하면 놓은 본문 Actor도 치운다.
        if (auto marked = set.MarkReadOnly(asset); !marked) {
            for (const ObjectHandle actor : out.actors_) {
                (void)world.DestroyActor(actor);
            }

            return fail(marked.Error());
        }

        Log::Warning(LogPrefabEditSession,
                     "Prefab {Prefab} opened read-only: {Retyped} stored field values changed "
                     "type or use types that are not registered; they were reset; restore the old "
                     "types to keep them",
                     asset.value, out.retypedFields_);
    }

    out.aliases_ = Move(aliases);
    out.pathAliases_ = Move(pathAliases);
    out.asset_ = asset;
    return Result<void>::Success();
}

PrefabEditSession::PrefabEditSession(Allocator& allocator) noexcept
    : actors_(allocator), nodes_(allocator), nested_(allocator), aliases_(allocator),
      pathAliases_(allocator) {
}

Result<Guid> PrefabEditSession::NodeGuid(ObjectHandle node) noexcept {
    if (node.IsNull()) {
        return Result<Guid>::Failure(ErrorCode::InvalidArgument);
    }

    if (const Guid* found = nodes_.Find(node)) {
        return Result<Guid>::Success(*found);
    }

    auto issued = TryNewGuid();
    if (!issued) {
        return Result<Guid>::Failure(issued.Error());
    }

    if (auto inserted = nodes_.Insert(node, issued.Value()); !inserted) {
        return Result<Guid>::Failure(inserted.Error());
    }

    return issued;
}

PrefabNodeGuids PrefabEditSession::Guids() noexcept {
    return PrefabNodeGuids{&PrefabEditSession::Lookup, this};
}

void PrefabEditSession::Forget(ObjectHandle node) noexcept {
    (void)nodes_.Erase(node);
}

void PrefabEditSession::Clear() noexcept {
    asset_ = AssetId{};
    actors_.Clear();
    nodes_.Clear();
    nested_.Clear();
    aliases_.Clear();
    pathAliases_.Clear();
    variant_ = PrefabInstanceId{};
    base_ = AssetId{};
    retypedFields_ = 0;
}

PrefabSaveInput PrefabEditSession::SaveInput(PrefabWorld& prefabs) noexcept {
    PrefabSaveInput input;
    input.roots = actors_.View();
    input.guids = Guids();
    input.prefabs = &prefabs;
    input.nested = nested_.View();
    input.variant = variant_;
    input.aliases = aliases_.View();
    input.pathAliases = pathAliases_.View();
    input.retypedFields = retypedFields_;
    return input;
}

Result<Guid> PrefabEditSession::Lookup(ObjectHandle node, void* user) noexcept {
    return static_cast<PrefabEditSession*>(user)->NodeGuid(node);
}

Result<void> OpenPrefabForEditing(PrefabWorld& prefabs,
                                  const SharedPtr<const PrefabArchetype>& archetype,
                                  ObjectHandle level, RetypedFieldPolicy retypedField,
                                  PrefabEditSession& out, AssetDiagnostic* failure) noexcept {
    out.Clear();
    PrefabPlaceOptions place;
    place.retypedField = retypedField;
    if (auto placed =
            PrefabEditOpenAccess::PlaceBody(prefabs, archetype, level, out, place, failure);
        !placed) {
        out.Clear();
        return placed;
    }

    out.asset_ = archetype->Asset();
    return Result<void>::Success();
}

Result<void> OpenPrefabAssetForEditing(const PrefabEditOpenInput& input, PrefabEditSession& out,
                                       AssetDiagnostic* failure) noexcept {
    out.Clear();
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    return PrefabEditOpenAccess::OpenAsset(input, out, failure);
}

} // namespace rocks
