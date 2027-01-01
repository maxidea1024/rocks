#include "PrefabArchetypeFinish.h"
#include "PrefabBodyNodes.h"
#include "PrefabEmptiedRequiredHooks.h"
#include "PrefabOverrideApply.h"
#include "PrefabOverrideMigrate.h"
#include "PrefabRowShape.h"
#include "PrefabRowWrite.h"
#include "PrefabVanishedArchetype.h"
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/NumericLimits.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ConstructionContext.h>
#include <Object/PathTarget.h>
#include <Object/PreparedReferences.h>
#include <Object/PropertyPath.h>
#include <Object/TemporaryRegistryBinder.h>
#include <Platform/Atomics.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabGraphStage.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabResolve.h>
#include <Prefab/PrefabSpawn.h>
#include <Prefab/PrefabVanished.h>
#include <World/EntityRemap.h>
#include <World/VanishedComponents.h>
#include <WorldBody/WorldBody.h>
#include <WorldBody/WorldBodyRegistryBinding.h>

// 기준·중첩 있는 prefab의 펼치기다(Docs/Design/Prefab/12-Pf6NestingVariant.ko.md 15.16·15.17·
// 15.20절 PF6c2). 걷기(PrefabResolve.cpp)가 모은 입력을 임시 Registry에 층마다 올려 묶음 집합을
// 적용하고 다시 인코딩한다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabExpand{"Prefab"};

// 펼치기 임시 Registry 문맥 ID의 high다(ASCII "PFEXPAND" — low는 프로세스 원자 순번).
constexpr uint64 PrefabExpandContextHigh = 0x5046455850414e44ull;
uint64 NextPrefabExpandContext = 0;

// 묶음에 속하지 않은 층(본문 층)과 여러 층에 같은 값이 있음의 표지다.
constexpr uint32 ExpandNoBundle = NumericLimits<uint32>::Max();

// 펼친 노드가 층 노드가 아니라 묶음 추가 노드라는 표지다(나누기 단위를 Outer로 정한다 —
// Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E2).
constexpr uint32 ExpandAddedOutput = NumericLimits<uint32>::Max();

// archetype 노드 node가 속한 부분 그래프 번호다(node는 NodeCount() 미만).
uint32 ExpandGraphOf(const PrefabArchetype& archetype, uint32 node) noexcept {
    const Span<const PrefabArchetypeGraph> graphs = archetype.Graphs();
    uint32 graph = 0;
    while (graph + 1 < graphs.Size() && node >= graphs[graph + 1].firstNode) {
        ++graph;
    }

    return graph;
}

// values를 order(새 자리 → 옛 자리)대로 다시 놓는다. 거짓이면 할당 실패다(values는 그대로).
template <class T>
bool ExpandPermute(Allocator& allocator, Array<T>& values, Span<const uint32> order) noexcept {
    Array<T> moved(allocator);
    if (!moved.TryReserve(order.Size())) {
        return false;
    }

    for (const uint32 from : order) {
        (void)moved.TryPushBack(Move(values[from]));
    }

    values = Move(moved);
    return true;
}

template <class T>
Result<T> ExpandFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset,
                     AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
        failure->code = error == ErrorCode::OutOfMemory ? AssetDiagnosticCode::None : code;
        failure->error = error;
        failure->asset = asset;
    }

    return Result<T>::Failure(error);
}

// 아래 단계가 채운 진단을 넘긴다(error·asset이 비었으면 채운다).
template <class T>
Result<T> ExpandForward(AssetDiagnostic* failure, ErrorCode error, AssetId asset) noexcept {
    if (failure != nullptr) {
        if (failure->error == ErrorCode::None) {
            failure->error = error;
        }

        if (failure->asset.IsNull()) {
            failure->asset = asset;
        }
    }

    return Result<T>::Failure(error);
}

bool IsSamePrefabPath(Span<const Guid> left, Span<const Guid> right) noexcept {
    if (left.Size() != right.Size()) {
        return false;
    }

    for (usize step = 0; step < left.Size(); ++step) {
        if (!(left[step] == right[step])) {
            return false;
        }
    }

    return true;
}

bool IsSamePrefabAddress(const PrefabNodeAddress& left, const PrefabNodeAddress& right) noexcept {
    return left.node == right.node &&
           IsSamePrefabPath(left.instancePath.View(), right.instancePath.View());
}

// set의 NestedInstance 추가 노드 수다(묶음의 추가 중첩 층 수 — 15.22절).
uint32 ExpandNestedInstanceCount(const PrefabOverrideSet& set) noexcept {
    uint32 count = 0;
    for (const PrefabAddedNode& node : set.added) {
        count += node.kind == PrefabAddedNodeKind::NestedInstance ? 1 : 0;
    }

    return count;
}

// 펼칠 층 하나다(본문 층, 묶음의 주 층 또는 추가 중첩 층 — 15.16·15.22절).
struct ExpandLayer {
    explicit ExpandLayer(Allocator& allocator) noexcept
        : prefix(allocator), entityPrefix(allocator), prefixTransforms(allocator),
          paths(allocator) {
    }

    const PrefabArchetype* archetype = nullptr;
    uint32 bundle = ExpandNoBundle;
    // 추가 중첩 층의 G(그 NestedInstance 추가 노드 NodeGuid)다. 본문 층·주 층은 빈 Guid다.
    Guid attach;
    // 층 접두 경로(바깥부터)와 원소마다 그 중첩 노드 transform이다.
    Array<Guid> prefix;
    // 층 Entity 접두다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O3 — 중첩 배치 틀을
    // 이은 값). 비면 prefix와 같다(ExpandEntityPrefix).
    Array<Guid> entityPrefix;
    Array<Transform> prefixTransforms;
    // 층 원형 경로 번호 → 펼친 경로 번호다.
    Array<uint32> paths;
    // 노드 0개 층(본문 byte 없음 — 모든 노드가 EditorOnly인 쿠킹 원형 등)은 null이다. 층 원형의
    // 부분 그래프를 함께 올린다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E5).
    UniquePtr<PrefabGraphStage> stage;
    Span<const ObjectHandle> staged;
};

// 집합 하나의 층 묶음이다(15.16절 — 주 층 뒤에 추가 중첩 층들).
struct ExpandBundle {
    explicit ExpandBundle(Allocator& allocator) noexcept
        : nodeInfo(allocator), stagedNodes(allocator), issues(allocator), issueNodes(allocator) {
    }

    const PrefabOverrideSet* set = nullptr;
    // set을 올린 집합이다(Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.2절 M1 — 올렸으면
    // set이 이것을 가리킨다, 아니면 null).
    UniquePtr<PrefabOverrideSet> migrated;
    // nested 묶음의 instanceGuid N이다(기준 묶음은 빈 Guid — 다시 매기지 않는다).
    Guid attach;
    uint32 firstLayer = 0;
    uint32 layerCount = 0;
    UniquePtr<prefab_override_apply::OverridePlan> plan;
    // 묶음 층 노드 정보·Stage 노드를 층 순서로 이은 것이다.
    Array<PrefabNodeInfo> nodeInfo;
    Array<ObjectHandle> stagedNodes;
    UniquePtr<prefab_override_apply::OverrideApply> apply;
    // 적용 진단과 진단마다 실효 노드 번호다(적용 문맥은 임시 Registry와 함께 놓으므로 옮겨 둔다).
    Array<PrefabOverrideIssue> issues;
    Array<uint32> issueNodes;
};

// 층의 Entity 접두다(틀이 없으면 주소 접두 그대로).
Span<const Guid> ExpandEntityPrefix(const ExpandLayer& layer) noexcept {
    return layer.entityPrefix.IsEmpty() ? layer.prefix.View() : layer.entityPrefix.View();
}

// 경로 행의 Entity 경로다(비면 주소 경로 그대로 — 16.33.2절 O3).
Span<const Guid> ExpandRowEntityPath(const PrefabArchetypePath& row) noexcept {
    return row.entityPath.IsEmpty() ? row.path.View() : row.entityPath.View();
}

// plan의 실효 노드 node(원형 노드 — archetypeCount 미만)가 속한 묶음 안 층 번호다.
uint32 ExpandLocalLayer(const prefab_override_apply::OverridePlan& plan, usize node) noexcept {
    uint32 local = 0;
    while (local + 1 < plan.layerStarts.Size() && plan.layerStarts[local + 1] <= node) {
        ++local;
    }

    return local;
}

// nested 묶음 N 다시 매기기 문맥이다(RemapStagedEntities user).
struct ExpandBundleRemap {
    const ExpandBundle* bundle = nullptr;
    const ExpandLayer* layers = nullptr;
};

// 묶음 지역 값을 묶음 주 층의 Entity 접두(중첩 배치 틀 — 없으면 [N])로 감싼다.
Result<Guid> ExpandIssueUnderAttach(void* user, Guid old) noexcept {
    const auto& remap = *static_cast<const ExpandBundleRemap*>(user);
    const ExpandLayer& main = remap.layers[remap.bundle->firstLayer];
    return Result<Guid>::Success(DerivePrefabAddressEntity(ExpandEntityPrefix(main), old));
}

// 만들지 않은 실효 노드(삭제·만들지 않은 추가 노드)의 층 Entity → 빈 Guid다(그 SoftEntityId 값을
// 지운다 — 13.6.2절).
Result<void> ExpandAddMissingEntities(void* user, Array<EntityRemap>& out) noexcept {
    const auto& remap = *static_cast<const ExpandBundleRemap*>(user);
    const ExpandBundle& bundle = *remap.bundle;
    const prefab_override_apply::OverridePlan& plan = *bundle.plan;
    const Span<const ObjectHandle> nodes = bundle.apply->EffectiveNodes();
    for (usize node = 0; node < nodes.Size(); ++node) {
        if (!nodes[node].IsNull()) {
            continue;
        }

        // 주 층 빈 경로 흡수 후보 추가 노드는 같은 Entity의 원형 노드가 있다 — 지우지
        // 않는다(흡수하지 못한 고아도 그 Entity는 원형 노드 몫이다,
        // Docs/Design/Prefab 16.28.7·16.29.8절). 중첩 경로·층 후보는 평소처럼 지운다.
        if (node >= plan.archetypeCount &&
            bundle.apply->AbsorbKeepsEntity(static_cast<uint32>(node - plan.archetypeCount))) {
            continue;
        }

        // 추가 중첩 층 노드는 G 다시 매기기 뒤 값(Derive(G, NodeEntity))이다(15.22절).
        Guid from;
        if (node < plan.archetypeCount) {
            const uint32 local = ExpandLocalLayer(plan, node);
            const ExpandLayer& layer = remap.layers[bundle.firstLayer + local];
            from = layer.archetype->NodeEntity(static_cast<uint32>(node - plan.layerStarts[local]));
            if (layer.attach != Guid{}) {
                from = DerivePrefabEntityId(layer.attach, from);
            }
        } else {
            from = bundle.apply->NodeGuid(node);
        }

        if (!out.TryPushBack(EntityRemap{from, Guid{}})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 추가 중첩 층 G 다시 매기기 문맥이다(RemapStagedEntities user — 15.22절).
struct ExpandLayerRemap {
    const ExpandLayer* layer = nullptr;
};

Result<Guid> ExpandIssueUnderLayer(void* user, Guid old) noexcept {
    const auto& remap = *static_cast<const ExpandLayerRemap*>(user);
    return Result<Guid>::Success(DerivePrefabEntityId(remap.layer->attach, old));
}

// 층에서 만들지 않은 노드의 NodeEntity → Derive(G, NodeEntity)다(지운 Actor를 가리키는 층 안 값도
// G frame으로 옮겨 N 다시 매기기가 묶음 진단으로 비우게 한다).
Result<void> ExpandShiftMissingIntoLayer(void* user, Array<EntityRemap>& out) noexcept {
    const ExpandLayer& layer = *static_cast<const ExpandLayerRemap*>(user)->layer;
    for (usize node = 0; node < layer.staged.Size(); ++node) {
        if (!layer.staged[node].IsNull()) {
            continue;
        }

        const Guid entity = layer.archetype->NodeEntity(static_cast<uint32>(node));
        if (!out.TryPushBack(EntityRemap{entity, DerivePrefabEntityId(layer.attach, entity)})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> ExpandReportBundleCleared(void* user, usize node, ObjectHandle, Guid) noexcept {
    return static_cast<const ExpandBundleRemap*>(user)->bundle->apply->AddBodyIssue(node);
}

Result<Guid> ExpandIssueSame(void*, Guid old) noexcept {
    return Result<Guid>::Success(old);
}

// 끝 검사가 값을 지운 펼친 노드를 표지한다(user = 표지 배열).
Result<void> ExpandMarkFinalCleared(void* user, usize node, ObjectHandle, Guid) noexcept {
    (*static_cast<Array<uint8>*>(user))[node] = 1;
    return Result<void>::Success();
}

// 항목 하나의 펼치기다(기준·중첩 칸이 있는 입력).
class PrefabExpander {
public:
    using Lookup = const PrefabArchetype* (*)(void* user, AssetId asset) noexcept;

    PrefabExpander(Allocator& allocator, TypeRegistry& types,
                   ClassDefaultsConfiguration configuration, NamePool* names,
                   PrefabArchetypeInput& input, Lookup lookup, void* lookupUser,
                   AssetDiagnostic* failure) noexcept
        : allocator_(allocator), types_(types), configuration_(configuration), names_(names),
          input_(input), lookup_(lookup), lookupUser_(lookupUser), failure_(failure),
          layers_(allocator), bundles_(allocator), paths_(allocator), nodes_(allocator),
          info_(allocator), nodePaths_(allocator), entities_(allocator), keys_(allocator),
          outputLayers_(allocator), outputGraphs_(allocator), graphStarts_(allocator),
          roots_(allocator), finalCleared_(allocator),
          rows_(allocator, configuration != ClassDefaultsConfiguration::Editor, input.asset,
                failure, &PrefabExpander::OnRowIssue, this),
          rowIssues_(allocator), issues_(allocator), aliases_(allocator), nestedAliases_(allocator),
          pathAliases_(allocator), replacedRoots_(allocator), movedRoots_(allocator) {
    }

    Result<SharedPtr<const PrefabArchetype>> Run() noexcept;

    // 기준 원형 source 하나에서 사라진 선언 부분을 뺀다(39-VanishedSubobjects 16.46.6절). 입력은
    // source를 기준으로 둔 빈 집합이어야 한다.
    Result<SharedPtr<const PrefabArchetype>>
    Refresh(const SharedPtr<const PrefabArchetype>& source) noexcept {
        refreshed_ = source;
        return Run();
    }

private:
    using Out = SharedPtr<const PrefabArchetype>;

    AssetId Asset() const noexcept {
        return input_.asset;
    }

    bool Cooked() const noexcept {
        return configuration_ != ClassDefaultsConfiguration::Editor;
    }

    Result<void> Fail(ErrorCode error,
                      AssetDiagnosticCode code = AssetDiagnosticCode::None) const noexcept {
        return ExpandFail<void>(failure_, error, Asset(), code);
    }

    Result<void> Contract(const char* what) const noexcept;
    Result<void> BuildLayers() noexcept;
    // entityFrame은 중첩 배치 틀이다(PrefabPlacement::entityFrame — 기준 묶음은 빈다).
    Result<void> AddBundle(const PrefabOverrideSet& set, AssetId prefab, Guid attach,
                           const Transform* transform, Span<const Guid> entityFrame) noexcept;
    Result<void> BuildPaths() noexcept;
    // 층 원형 별칭을 층 접두로 올린 펼친 별칭 표다(Docs/Design/Prefab/23-Pf7eUnpack.ko.md
    // 16.32.6절).
    Result<void> BuildAliases() noexcept;
    Result<void> CheckNodeLimit() const noexcept;
    Result<void> BuildPlans() noexcept;
    // 층 원형이나 추가 노드에 Sparks 클래스가 있어 임시 Registry를 묶어야 하는지다.
    bool NeedsBinding() const noexcept;
    // 임시 Registry 안의 단계 전부다(Stage → 적용 → 다시 매기기 → 끝 검사 → Commit → 인코딩).
    Result<void> Expand(ObjectRegistry& registry, const ObjectAccessContext& access,
                        Array<RootRef<Object>>& held, Array<PrefabArchetypeGraph>& graphs) noexcept;
    Result<void> StageLayers(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ConstructionContext& transaction) noexcept;
    // 층에서 사라진 선언 부분에 붙어 있던 것을 옮기고 새 root를 적는다(refreshed_일 때만).
    Result<void> RelocateVanished(ConstructionContext& transaction,
                                  const ExpandLayer& layer) noexcept;
    // 클래스에 새로 생긴 선언 부분을 펼친 노드에 더한다(refreshed_일 때만 — Commit 뒤).
    Result<void> AppendDeclared(ObjectRegistry& registry, const ObjectAccessContext& access,
                                Span<const RootRef<Object>> held) noexcept;
    // RelocateVanished가 적은 새 root의 주소를 replacedRoots_에 넣는다.
    Result<void> NoteReplacedRoots() noexcept;
    Result<void> CheckFrameCollision(ConstructionContext& transaction) noexcept;
    Result<bool> TargetMayHoldSoftEntityIds(ConstructionContext& transaction,
                                            const ExpandBundle& bundle,
                                            uint32 address) const noexcept;
    Result<void> ApplyBundles(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ConstructionContext& transaction) noexcept;
    Result<void> RemapAddedLayers(ConstructionContext& transaction) noexcept;
    Result<void> RemapBundles(ConstructionContext& transaction) noexcept;
    Result<void> CollectOutput() noexcept;
    // 펼친 노드 Entity가 겹치지 않는지 본다(틀이 있을 때만 — 16.33.2절 O3).
    Result<void> CheckOutputEntities() const noexcept;
    Result<void> CollectBundleOutput(const ExpandBundle& bundle) noexcept;
    // layer·graph는 그 노드의 층과 층 원형 그래프 번호다(추가 노드는 ExpandAddedOutput — 나누기
    // 단위, 16.38.1절 E2).
    Result<void> PushOutput(ObjectHandle handle, const PrefabNodeInfo& info, uint32 path,
                            uint32 layer, uint32 graph) noexcept;
    // 펼친 노드를 단위로 묶어 부분 그래프로 나누고(탐욕 묶기) 노드 순서를 그래프 순으로 놓는다
    // (16.38.1절 E2 — 그래프 하나면 순서 그대로). graphStarts_를 채운다.
    Result<void> PartitionOutput(ObjectRegistry& registry,
                                 const ObjectAccessContext& access) noexcept;
    Result<void> RunFinalCheck(ConstructionContext& transaction) noexcept;
    // 참조 행(15.24절): 입력 계약, 분류와 강한 자리 쓰기(Commit 전), weak 자리 쓰기(Commit 뒤).
    Result<void> CheckCrossReferences() const noexcept;
    // 대상 찾기(주소 Entity → 펼친 노드)·분류·강한 자리 쓰기다(쓰기는 공용 부품 rows_ —
    // Docs/Design/Prefab 15.29.10절).
    Result<void> WriteCrossReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ConstructionContext& transaction) noexcept;
    // 행 진단을 펼친 원형 진단으로 남긴다(rows_의 진단 콜백 — user = 이 펼치기).
    static Result<void> OnRowIssue(void* user, AssetDiagnosticCode code, usize row) noexcept;
    Result<void> CheckNodeSet(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Span<const RootRef<Object>> held) noexcept;
    Result<void> CollectIssues() noexcept;
    uint32 BundleNodePath(const ExpandBundle& bundle, uint32 node) const noexcept;

    Allocator& allocator_;
    TypeRegistry& types_;
    ClassDefaultsConfiguration configuration_;
    NamePool* names_ = nullptr;
    PrefabArchetypeInput& input_;
    Lookup lookup_ = nullptr;
    void* lookupUser_ = nullptr;
    AssetDiagnostic* failure_ = nullptr;
    // 본문 층 원형이다(캐시하지 않는다 — 층이 가리킨다).
    SharedPtr<const PrefabArchetype> body_;
    Array<ExpandLayer> layers_;
    Array<ExpandBundle> bundles_;
    Array<PrefabArchetypePath> paths_;
    // 펼친 노드(순서), 노드 정보, 펼친 경로 번호, 주소 Entity, root handle이다.
    Array<ObjectHandle> nodes_;
    Array<PrefabNodeInfo> info_;
    Array<uint32> nodePaths_;
    Array<Guid> entities_;
    // 펼친 노드의 주소 열쇠다(AddressEntity(주소 경로, NodeGuid) — 교차 행 대상 표, 틀이 없으면
    // entities_와 같다).
    Array<Guid> keys_;
    // 펼친 노드마다 층 번호(추가 노드는 ExpandAddedOutput)와 층 원형 그래프 번호, 부분 그래프 시작
    // 번호다(PartitionOutput).
    Array<uint32> outputLayers_;
    Array<uint32> outputGraphs_;
    Array<uint32> graphStarts_;
    Array<ObjectHandle> roots_;
    // 끝 검사가 값을 지운 펼친 노드 표지다(nodes_ 길이).
    Array<uint8> finalCleared_;
    // 참조 행 쓰기 상태와 행 진단이다.
    prefab_row_write::RowWriter rows_;
    Array<PrefabArchetypeIssue> rowIssues_;
    Array<PrefabArchetypeIssue> issues_;
    // 펼친 별칭(from → 펼친 대상 주소)이다.
    Array<PrefabArchetypePartAlias> aliases_;
    // 대상 경로가 있는 asset 별칭이다(25-Pf7e3c2Session 16.33.16절 S12 — 중첩 배치 아래를
    // 가리켜 본문 층 해석에 넘기지 않고 펼친 별칭에 그대로 더한다).
    Array<PrefabNodeAlias> nestedAliases_;
    // 펼친 접두 별칭(from → 펼친 대상 경로)이다(24-Pf7e3OneLevel 16.33.12절).
    Array<PrefabArchetypePartPathAlias> pathAliases_;
    bool layerChangedDefaults_ = false;
    bool emptiedRequired_ = false;
    Array<PrefabReplacedRoot> replacedRoots_;
    // 사라진 선언 부분을 빼는 펼치기의 원형이다(아니면 null).
    SharedPtr<const PrefabArchetype> refreshed_;
    PrefabEmptiedRequiredHooks emptiedHooks_;
    // 사라진 root의 원형 노드 번호와 그 자리를 이어받은 것이다.
    Array<ReplacedVanishedRoot> movedRoots_;
};

Result<void> PrefabExpander::Contract(const char* what) const noexcept {
    Log::Error(LogPrefabExpand, "Prefab {Prefab} expansion input is malformed: {What}",
               Asset().value, what);
    return Fail(ErrorCode::InvalidArgument);
}

bool PrefabExpander::NeedsBinding() const noexcept {
    for (const ExpandLayer& layer : layers_) {
        if (layer.archetype == nullptr) {
            continue;
        }

        for (const PrefabArchetypeGraph& graph : layer.archetype->Graphs()) {
            if (WorldBodyNeedsBinding(types_, graph.types.View())) {
                return true;
            }
        }
    }

    // 층 원형에 없는 타입은 추가 Object 노드가 들여온다.
    if (types_.GetTemporaryRegistryBinder() == nullptr) {
        return false;
    }

    for (const ExpandBundle& bundle : bundles_) {
        if (!bundle.plan) {
            continue;
        }

        for (const prefab_override_apply::AddedNodePlan& planned : bundle.plan->added) {
            if (planned.known && NeedsTemporaryRegistryBinder(types_, planned.lease.Schema().id)) {
                return true;
            }
        }
    }

    return false;
}

Result<SharedPtr<const PrefabArchetype>> PrefabExpander::Run() noexcept {
    if (names_ == nullptr) {
        (void)Contract("the input has no name pool");
        return Result<Out>::Failure(ErrorCode::InvalidArgument);
    }

    if (auto built = BuildLayers(); !built) {
        return Result<Out>::Failure(built.Error());
    }

    if (auto checked = CheckCrossReferences(); !checked) {
        return Result<Out>::Failure(checked.Error());
    }

    if (auto built = BuildPaths(); !built) {
        return Result<Out>::Failure(built.Error());
    }

    if (auto built = BuildAliases(); !built) {
        return Result<Out>::Failure(built.Error());
    }

    if (auto built = BuildPlans(); !built) {
        return Result<Out>::Failure(built.Error());
    }

    // plan 뒤에 센다(추가 Object의 선언 subobject 수는 plan의 타입 lease가 안다 — 15.21절).
    if (auto checked = CheckNodeLimit(); !checked) {
        return Result<Out>::Failure(checked.Error());
    }

    Array<PrefabArchetypeGraph> graphs(allocator_);
    Result<void> expanded = Result<void>::Success();
    {
        RegistryOptions options;
        options.names = names_;
        const uint64 sequence = platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
            &NextPrefabExpandContext, uint64{1});
        ObjectRegistry registry(allocator_, types_,
                                ContextId{PrefabExpandContextHigh, sequence + 1}, options);
        const ObjectAccessContext access = registry.OwnerAccess();
        // 호출자가 다른 Registry의 접근 scope 안(예: 레벨 쿠킹 재인코드의 임시 Registry)에서 불러도
        // 임시 Registry 객체 접근은 그 Registry 문맥으로 한다 — 바깥 scope가 남으면 WrongContext다.
        ObjectAccessScope scope(access);
        Array<RootRef<Object>> held(allocator_);
        // Sparks 클래스 노드가 있을 때만 묶는다(묶을 때마다 프로그램을 링크한다 —
        // Docs/Design/ScriptRuntime/54-EI11.ko.md 54.3절).
        WorldBodyRegistryBinding binding("Prefab", Asset().value, "expansion");
        if (NeedsBinding()) {
            if (auto bound = binding.Bind(registry); !bound) {
                expanded = Fail(bound.Error());
            }
        }

        if (expanded) {
            expanded = Expand(registry, access, held, graphs);
        }

        // Registry를 닫기 전에 그것을 가리키는 것을 모두 놓는다(쥔 root·적용 문맥·Stage).
        for (RootRef<Object>& root : held) {
            root.Reset();
        }

        for (ExpandBundle& bundle : bundles_) {
            bundle.apply = UniquePtr<prefab_override_apply::OverrideApply>();
        }

        for (ExpandLayer& layer : layers_) {
            layer.stage = UniquePtr<PrefabGraphStage>();
            layer.staged = {};
        }

        const auto closed = registry.Shutdown(access);
        binding.Release(closed.IsOk());
        if (!closed) {
            Log::Error(LogPrefabExpand,
                       "Prefab {Prefab} expansion could not close its temporary registry: {Error}",
                       Asset().value, ErrorCodeName(closed.Error()));
            if (expanded) {
                return ExpandFail<Out>(failure_, closed.Error(), Asset());
            }
        }
    }

    if (!expanded) {
        return Result<Out>::Failure(expanded.Error());
    }

    // 그래프마다 다시 인코딩한 표의 판정(15.17절 — 지금 기본값으로 인코딩했으므로 기본값 변경은
    // 없다)과 원형 NodeTable이다(outer는 원형 번호 — 16.38.1절 E8).
    PrefabArchetypeParts parts(allocator_);
    Array<GraphNodeTableEntry> table(allocator_);
    for (PrefabArchetypeGraph& graph : graphs) {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyTableOptions options;
        options.configuration = configuration_;
        options.label = "Prefab body";
        options.diagnostic = &code;
        const WorldBodyTables tables{graph.types.View(), graph.subobjects.View()};
        if (auto judged = CheckWorldBodyTables(allocator_, types_, tables, options, graph.judged);
            !judged) {
            return ExpandFail<Out>(failure_, judged.Error(), Asset(), code);
        }

        if (auto read = AppendPrefabGraphNodeTable(allocator_, graph, table); !read) {
            return ExpandFail<Out>(failure_, read.Error(), Asset());
        }
    }

    if (auto collected = CollectIssues(); !collected) {
        return Result<Out>::Failure(collected.Error());
    }

    parts.asset = input_.asset;
    // 층 원형 뿌리 입력의 base는 기준 표지(자기 asset)라 기준 원형의 값을 옮긴다.
    parts.variantBase = refreshed_.Get() != nullptr           ? refreshed_->VariantBase()
                        : input_.layeredBase.Get() != nullptr ? input_.layeredBase->VariantBase()
                                                              : input_.base;
    parts.resolvedRevision = input_.resolvedRevision;
    parts.configuration = configuration_;
    parts.graphs = Move(graphs);
    parts.nodeInfo = Move(info_);
    parts.nodePaths = Move(nodePaths_);
    parts.paths = Move(paths_);
    parts.issues = Move(issues_);
    // 층 집합이 지운 대상의 별칭은 Finish가 버린다.
    parts.aliases = Move(aliases_);
    parts.aliasTargetsRequired = false;
    parts.pathAliases = Move(pathAliases_);
    parts.layerChangedDefaults = layerChangedDefaults_;
    parts.emptiedRequired = emptiedRequired_;
    parts.replacedRoots = Move(replacedRoots_);
    if (!parts.layered.TryAppend(input_.layered.View())) {
        return ExpandFail<Out>(failure_, ErrorCode::OutOfMemory, Asset());
    }

    parts.layeredBase = input_.layeredBase;
    parts.leases = Move(input_.leases);
    if (refreshed_.Get() != nullptr) {
        // 경로 표의 순서가 그대로라 진단의 경로 번호도 그대로다.
        if (!parts.issues.TryAppend(refreshed_->ResolveIssues())) {
            return ExpandFail<Out>(failure_, ErrorCode::OutOfMemory, Asset());
        }

        if (refreshed_->HeldLeaseCount() != 0 || refreshed_->HoldsLeaseSource()) {
            parts.leaseSource = refreshed_;
        }
    }

    return FinishPrefabArchetype(allocator_, types_, Move(parts), table.View(), failure_);
}

Result<void> PrefabExpander::AddBundle(const PrefabOverrideSet& set, AssetId prefab, Guid attach,
                                       const Transform* transform,
                                       Span<const Guid> entityFrame) noexcept {
    const PrefabArchetype* archetype = lookup_(lookupUser_, prefab);
    if (archetype == nullptr) {
        return Contract("a base or nested prefab has no resolved archetype");
    }

    ExpandLayer layer(allocator_);
    layer.archetype = archetype;
    layer.bundle = static_cast<uint32>(bundles_.Size());
    if (transform != nullptr &&
        (!layer.prefix.TryPushBack(attach) || !layer.prefixTransforms.TryPushBack(*transform) ||
         !layer.entityPrefix.TryAppend(entityFrame))) {
        return Fail(ErrorCode::OutOfMemory);
    }

    ExpandBundle bundle(allocator_);
    bundle.set = &set;
    bundle.attach = attach;
    bundle.firstLayer = static_cast<uint32>(layers_.Size());
    bundle.layerCount = 1;
    layerChangedDefaults_ = layerChangedDefaults_ || archetype->ChangedDefaults();
    const uint32 bundleIndex = layer.bundle;
    if (!layers_.TryPushBack(Move(layer))) {
        return Fail(ErrorCode::OutOfMemory);
    }

    // 추가 중첩 층(15.22절): NestedInstance 추가 노드 순서로 주 층 뒤에 둔다. 접두는 주 층 접두 +
    // [G]이다(주 층은 번호로 읽는다 — 담기가 배열을 옮길 수 있다).
    for (uint32 index = 0; index < set.added.Size(); ++index) {
        const PrefabAddedNode& added = set.added[index];
        if (added.kind != PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        const PrefabArchetype* nested = lookup_(lookupUser_, added.prefab.asset);
        if (nested == nullptr) {
            return Contract("an added nested prefab has no resolved archetype");
        }

        ExpandLayer inner(allocator_);
        inner.archetype = nested;
        inner.bundle = bundleIndex;
        inner.attach = set.addresses[set.archetypeNodes + index].node;
        const ExpandLayer& main = layers_[bundle.firstLayer];
        // 추가 중첩 층은 틀이 없다(주 층 Entity 접두 + [G] — 주 층에 틀이 있을 때만 따로 둔다).
        if (!main.entityPrefix.IsEmpty() &&
            (!inner.entityPrefix.TryAppend(main.entityPrefix.View()) ||
             !inner.entityPrefix.TryPushBack(inner.attach))) {
            return Fail(ErrorCode::OutOfMemory);
        }

        if (!inner.prefix.TryAppend(main.prefix.View()) ||
            !inner.prefix.TryPushBack(inner.attach) ||
            !inner.prefixTransforms.TryAppend(main.prefixTransforms.View()) ||
            !inner.prefixTransforms.TryPushBack(added.transform) ||
            !layers_.TryPushBack(Move(inner))) {
            return Fail(ErrorCode::OutOfMemory);
        }

        ++bundle.layerCount;
        layerChangedDefaults_ = layerChangedDefaults_ || nested->ChangedDefaults();
    }

    if (!bundles_.TryPushBack(Move(bundle))) {
        return Fail(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::BuildLayers() noexcept {
    // 입력 모양(15.21절 — 손으로 만든 입력의 칸을 조용히 버리지 않는다).
    if (!input_.base.IsNull() && (input_.objectCount != 0 || !input_.body.IsEmpty() ||
                                  !input_.nested.IsEmpty() || !input_.crossReferences.IsEmpty())) {
        return Contract("a variant input also holds a body, nested placements or reference rows");
    }

    if (input_.base.IsNull() && !IsEmptyPrefabOverrideSet(input_.overrides)) {
        return Contract("an input without a base holds variant overrides");
    }

    // 별칭 형식(Docs/Design/Prefab/23-Pf7eUnpack.ko.md 16.32.6절 U14 — 본문 층이 대상을 본다).
    if (auto checked =
            CheckPrefabAssetAliases(Asset(), input_.aliases.View(), input_.objectCount != 0,
                                    !input_.base.IsNull(), failure_);
        !checked) {
        return checked;
    }

    // 접두 별칭 형식(24-Pf7e3OneLevel 16.33.12·16.33.13절 — 사슬이 끊긴 별칭은 원형 마무리가
    // 버린다).
    if (auto checked = CheckPrefabAssetPathAliases(Asset(), input_.pathAliases.View(),
                                                   !input_.base.IsNull(), failure_);
        !checked) {
        return checked;
    }

    // 묶음 적용 문맥이 묶음 칸(노드 정보)을 가리키므로 미리 자리를 잡아 옮겨지지 않게 한다.
    const usize bundleCount = input_.base.IsNull() ? input_.nested.Size() : 1;
    usize addedLayers = ExpandNestedInstanceCount(input_.overrides);
    for (const PrefabPlacement& nested : input_.nested) {
        addedLayers += ExpandNestedInstanceCount(nested.overrides);
    }

    if (!layers_.TryReserve(bundleCount + addedLayers + 1) || !bundles_.TryReserve(bundleCount)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    // 기준이 있으면 묶음 하나다(주 층 = 기준 펼침, 접두 없음 — 다시 매기지 않는다).
    if (!input_.base.IsNull()) {
        return AddBundle(input_.overrides, input_.base, Guid{}, nullptr, {});
    }

    // 본문 층(본문만 담은 입력의 평범한 해석 — 캐시하지 않는다).
    if (input_.objectCount != 0) {
        PrefabArchetypeInput body(allocator_);
        body.asset = input_.asset;
        body.contentRevision = input_.contentRevision;
        body.objectCount = input_.objectCount;
        body.body = Move(input_.body);
        body.nodeInfo = Move(input_.nodeInfo);
        body.bodyTypes = Move(input_.bodyTypes);
        body.bodySubobjects = Move(input_.bodySubobjects);
        body.refresh = Move(input_.refresh);
        for (PrefabNodeAlias& alias : input_.aliases) {
            Array<PrefabNodeAlias>& to = alias.toPath.IsEmpty() ? body.aliases : nestedAliases_;
            if (!to.TryPushBack(Move(alias))) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }

        input_.aliases.Clear();
        auto made =
            ResolvePrefabArchetype(allocator_, types_, configuration_, Move(body), failure_);
        if (!made) {
            return ExpandForward<void>(failure_, made.Error(), Asset());
        }

        body_ = Move(made.Value());
        ExpandLayer layer(allocator_);
        layer.archetype = body_.Get();
        if (!layers_.TryPushBack(Move(layer))) {
            return Fail(ErrorCode::OutOfMemory);
        }

        layerChangedDefaults_ = layerChangedDefaults_ || body_->ChangedDefaults();
    }

    for (const PrefabPlacement& nested : input_.nested) {
        if (auto added = AddBundle(nested.overrides, nested.prefab.asset, nested.instanceGuid,
                                   &nested.transform, nested.entityFrame.View());
            !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::BuildPaths() noexcept {
    if (!paths_.TryPushBack(PrefabArchetypePath(allocator_))) {
        return Fail(ErrorCode::OutOfMemory);
    }

    // 층 접두 행과 층 원형 경로 행을 모두 둔다(쓰는 노드가 없어도 — 진단 path가 가리킨다,
    // 15.20절). 접두가 빈 층의 빈 경로만 0번이다.
    for (ExpandLayer& layer : layers_) {
        const Span<const PrefabArchetypePath> inner = layer.archetype->Paths();
        if (!layer.paths.TryReserve(inner.Size())) {
            return Fail(ErrorCode::OutOfMemory);
        }

        for (const PrefabArchetypePath& row : inner) {
            if (layer.prefix.IsEmpty() && row.path.IsEmpty()) {
                (void)layer.paths.TryPushBack(0u);
                continue;
            }

            if (layer.prefix.Size() + row.path.Size() > MaxPrefabNestingDepth) {
                return Contract("an expanded path is longer than MaxPrefabNestingDepth");
            }

            // 경로 끝 중첩 배치의 prefab: 층 원형 안 경로면 그 행의 것, 층 접두 행이면 층 원형
            // 자신이다(접두 끝이 그 prefab의 배치다).
            PrefabArchetypePath full(allocator_);
            full.prefab = row.path.IsEmpty() ? layer.archetype->Asset() : row.prefab;
            if (!full.path.TryAppend(layer.prefix.View()) ||
                !full.path.TryAppend(row.path.View()) ||
                !full.transforms.TryAppend(layer.prefixTransforms.View()) ||
                !full.transforms.TryAppend(row.transforms.View())) {
                return Fail(ErrorCode::OutOfMemory);
            }

            // Entity 경로는 틀이 어딘가 있을 때만 따로 둔다(16.33.2절 O3 — 층 Entity 접두 ++ 층
            // 원형 행의 Entity 경로). 한 층 풀기가 주소를 얕게 해도 Entity 경로는 그대로라 별도
            // 한도로 본다.
            if (!layer.entityPrefix.IsEmpty() || !row.entityPath.IsEmpty()) {
                const Span<const Guid> head = ExpandEntityPrefix(layer);
                const Span<const Guid> tail = ExpandRowEntityPath(row);
                if (head.Size() + tail.Size() > MaxPrefabEntityPathDepth) {
                    Log::Error(LogPrefabExpand,
                               "Prefab {Prefab} expands to an entity path of {Length} instance "
                               "ids, more than the entity path limit {Limit}",
                               Asset().value, head.Size() + tail.Size(), MaxPrefabEntityPathDepth);
                    return Fail(ErrorCode::CapacityExceeded,
                                AssetDiagnosticCode::PrefabDepthExceeded);
                }

                if (!full.entityPath.TryAppend(head) || !full.entityPath.TryAppend(tail)) {
                    return Fail(ErrorCode::OutOfMemory);
                }
            }

            if (!paths_.TryPushBack(Move(full))) {
                return Fail(ErrorCode::OutOfMemory);
            }

            (void)layer.paths.TryPushBack(static_cast<uint32>(paths_.Size() - 1));
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::BuildAliases() noexcept {
    // 층마다 층 원형의 펼친 별칭을 층 접두로 올린다(16.32.6절 펼친 원형 — 본문 층은 asset 별칭).
    // 접두 별칭도 같다(16.33.12절). 이 입력 자신의 접두 별칭은 본문 층 원형에 없으므로(평범한
    // 원형은 중첩이 없다) 따로 더한다.
    for (const ExpandLayer& layer : layers_) {
        if (auto appended =
                AppendPrefabLayerAliasParts(*layer.archetype, layer.prefix.View(), aliases_);
            !appended) {
            return Fail(appended.Error());
        }

        if (auto appended = AppendPrefabLayerPathAliasParts(*layer.archetype, layer.prefix.View(),
                                                            pathAliases_);
            !appended) {
            return Fail(appended.Error());
        }

        // 사라진 root의 표와 빈 필수 필드 표지도 층에서 올린다(39-VanishedSubobjects 16.46.6절).
        emptiedRequired_ = emptiedRequired_ || layer.archetype->EmptiedRequired();
        if (auto appended = AppendPrefabLayerReplacedRoots(*layer.archetype, layer.prefix.View(),
                                                           replacedRoots_);
            !appended) {
            return Fail(appended.Error());
        }
    }

    // 대상 경로 별칭(16.33.16절 S12): 본문 층이 없으면 asset 별칭이 모두 여기 온다(본문 대상
    // 별칭은 형식 검사가 이미 거부했다).
    if (body_.Get() == nullptr) {
        for (PrefabNodeAlias& alias : input_.aliases) {
            if (!nestedAliases_.TryPushBack(Move(alias))) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }

        input_.aliases.Clear();
    }

    if (auto appended = AppendPrefabAssetAliasParts(nestedAliases_.View(), aliases_); !appended) {
        return Fail(appended.Error());
    }

    if (auto appended = AppendPrefabAssetPathAliasParts(input_.pathAliases.View(), pathAliases_);
        !appended) {
        return Fail(appended.Error());
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::CheckNodeLimit() const noexcept {
    usize total = 0;
    for (const ExpandLayer& layer : layers_) {
        total += layer.archetype->NodeCount();
    }

    // 추가 Object와 그 선언 subobject(아는 타입)다. DeclaredSubobject 항목은 그 subobject와 같은
    // 노드이고 NestedInstance는 층이 노드라 세지 않는다.
    for (const ExpandBundle& bundle : bundles_) {
        const PrefabOverrideSet& set = *bundle.set;
        for (usize index = 0; index < set.added.Size(); ++index) {
            if (set.added[index].kind == PrefabAddedNodeKind::Object) {
                const prefab_override_apply::AddedNodePlan& planned = bundle.plan->added[index];
                total += 1 + (planned.known ? planned.lease.Schema().subobjects.Size() : 0);
            }
        }
    }

    // 펼친 원형 합 한도다(부분 그래프로 나눈 뒤의 합 — Docs/Design/Prefab/
    // 30-Pf8cPartialGraphs.ko.md 16.38.1절 E2, 그래프 하나의 한도는 나누기가 본다).
    if (total > MaxPrefabInstanceNodes) {
        Log::Error(LogPrefabExpand,
                   "Prefab {Prefab} expands to {Count} nodes, more than the prefab node limit "
                   "{Limit}",
                   Asset().value, total, MaxPrefabInstanceNodes);
        return Fail(ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabNodeLimit);
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::BuildPlans() noexcept {
    for (ExpandBundle& bundle : bundles_) {
        auto plan = UniquePtr<prefab_override_apply::OverridePlan>::TryMake(allocator_, allocator_);
        if (!plan) {
            return Fail(plan.Error());
        }

        bundle.plan = Move(plan.Value());
        // 층 수 단언(15.22절 — 주 층만 넘기는 실수가 plan의 Unsupported로 보이지 않게).
        if (bundle.layerCount != ExpandNestedInstanceCount(*bundle.set) + 1) {
            return Contract("a bundle's layer count differs from its nested instance count");
        }

        Array<prefab_override_apply::OverridePlanLayer> layers(allocator_);
        if (!layers.TryReserve(bundle.layerCount)) {
            return Fail(ErrorCode::OutOfMemory);
        }

        for (uint32 local = 0; local < bundle.layerCount; ++local) {
            const ExpandLayer& member = layers_[bundle.firstLayer + local];
            (void)layers.TryPushBack(
                prefab_override_apply::OverridePlanLayer{member.archetype, member.attach});
        }

        AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
        if (auto built = prefab_override_apply::BuildOverridePlan(
                layers.View(), types_, *bundle.set, Cooked(), *bundle.plan, rejection);
            !built) {
            return Fail(built.Error(), rejection);
        }

        // 옛 스키마 버전 항목을 계획 앞에서 올린다(Docs/Design/Prefab/
        // 28-Pf7gOverrideMigration.ko.md 16.36.2절 M1 — 올렸으면 묶음이 올린 집합을 보고 계획을
        // 다시 만든다). 그래서 원형의 펼치기 진단(PrefabArchetype::ResolveIssues)의 항목 번호는
        // 에셋에 저장된 집합이 아니라 올린 집합 기준이다.
        auto migrated = UniquePtr<PrefabOverrideSet>::TryMake(allocator_, allocator_);
        if (!migrated) {
            return Fail(migrated.Error());
        }

        auto done = prefab_override_apply::MigrateOverrideSet(
            allocator_, types_, layers.View(), *bundle.plan, Cooked(), *migrated.Value());
        if (!done) {
            return Fail(done.Error());
        }

        if (done.Value()) {
            bundle.migrated = Move(migrated.Value());
            bundle.set = bundle.migrated.Get();
            if (auto built = prefab_override_apply::BuildOverridePlan(
                    layers.View(), types_, *bundle.set, Cooked(), *bundle.plan, rejection);
                !built) {
                return Fail(built.Error(), rejection);
            }
        }

        for (uint32 layer = 0; layer < bundle.layerCount; ++layer) {
            if (!bundle.nodeInfo.TryAppend(
                    layers_[bundle.firstLayer + layer].archetype->NodeInfo())) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::Expand(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    Array<RootRef<Object>>& held,
                                    Array<PrefabArchetypeGraph>& graphs) noexcept {
    {
        // transaction은 Registry보다 먼저 끝난다(Commit하지 않고 나가면 생성 역순 Rollback).
        ConstructionContext transaction(registry, access);
        if (auto staged = StageLayers(registry, access, transaction); !staged) {
            return staged;
        }

        if (auto checked = CheckFrameCollision(transaction); !checked) {
            return checked;
        }

        // 추가 중첩 층을 G로 다시 매긴 뒤 집합을 적용한다(15.17·15.22절 — 순수 G frame).
        if (auto shifted = RemapAddedLayers(transaction); !shifted) {
            return shifted;
        }

        if (auto applied = ApplyBundles(registry, access, transaction); !applied) {
            return applied;
        }

        if (auto remapped = RemapBundles(transaction); !remapped) {
            return remapped;
        }

        if (auto collected = CollectOutput(); !collected) {
            return collected;
        }

        if (auto checked = RunFinalCheck(transaction); !checked) {
            return checked;
        }

        if (auto written = WriteCrossReferences(registry, access, transaction); !written) {
            return written;
        }

        if (!held.TryResize(roots_.Size())) {
            return Fail(ErrorCode::OutOfMemory);
        }

        if (auto committed = transaction.Commit(roots_.View(), held.View()); !committed) {
            return Fail(committed.Error());
        }

        for (ExpandLayer& layer : layers_) {
            if (layer.stage.Get() == nullptr) {
                continue;
            }

            if (auto bound = layer.stage->Finish(); !bound) {
                return Fail(bound.Error());
            }
        }
    }

    // staged weak 대상은 게시된 객체만 되므로 weak 행은 Commit 뒤에 쓴다(15.24절).
    if (auto restored = rows_.RestoreWeak(registry, access); !restored) {
        return restored;
    }

    if (refreshed_.Get() != nullptr) {
        if (auto appended = AppendDeclared(registry, access, held.View()); !appended) {
            return appended;
        }

        if (auto noted = NoteReplacedRoots(); !noted) {
            return noted;
        }
    }

    if (auto checked = CheckNodeSet(registry, access, held.View()); !checked) {
        return checked;
    }

    // 부분 그래프로 나눠 그래프마다 인코딩한다(16.38.1절 E2·E3·E4 — 노드 0개 펼침은 그래프가
    // 없다).
    if (auto partitioned = PartitionOutput(registry, access); !partitioned) {
        return partitioned;
    }

    if (!nodes_.IsEmpty()) {
        if (auto made = EncodePrefabGraphs(allocator_, registry, types_, access, configuration_,
                                           nodes_.View(), info_.View(), entities_.View(),
                                           graphStarts_.View(), graphs, failure_, nullptr, nullptr,
                                           nullptr, {}, emptiedRequired_ && !Cooked());
            !made) {
            return ExpandForward<void>(failure_, made.Error(), Asset());
        }
    }

    for (ExpandBundle& bundle : bundles_) {
        if (!bundle.issueNodes.TryAppend(bundle.apply->IssueNodes())) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::StageLayers(ObjectRegistry& registry,
                                         const ObjectAccessContext& access,
                                         ConstructionContext& transaction) noexcept {
    for (usize index = 0; index < layers_.Size(); ++index) {
        ExpandLayer& layer = layers_[index];
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyLoadOptions load;
        load.limits = MakePrefabGraphLimits();
        load.configuration = configuration_;
        // 펼친 원형을 편집기가 다시 저장해도 못 찾은 바인딩을 잃지 않는다(15.17절).
        load.keepUnresolvedEventBindings = !Cooked();
        load.label = "Prefab body";
        load.diagnostic = &code;
        if (layer.bundle != ExpandNoBundle) {
            const ExpandBundle& bundle = bundles_[layer.bundle];
            const prefab_override_apply::OverridePlan& plan = *bundle.plan;
            if (!plan.skip.IsEmpty()) {
                const uint32 local = static_cast<uint32>(index) - bundle.firstLayer;
                load.skipNodes =
                    plan.skip.View().Slice(plan.layerStarts[local], plan.LayerCount(local));
            }
        }

        const PrefabArchetype& archetype = *layer.archetype;
        // 노드 0개 층은 본문이 없다(graph는 노드 0개를 담지 못한다 — 16.29.12절). 놓을 것이
        // 없으므로 Stage를 열지 않는다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.3절 B9 6 — 모든
        // 노드가 EditorOnly인 G의 쿠킹 원형).
        if (archetype.NodeCount() == 0) {
            layer.staged = {};
            continue;
        }

        auto stage = UniquePtr<PrefabGraphStage>::TryMake(allocator_, allocator_);
        if (!stage) {
            return Fail(stage.Error());
        }

        if (refreshed_.Get() != nullptr) {
            stage.Value()->JudgeAgain();
            load.hooks = &emptiedHooks_;
        }

        const Span<const uint8> skip = load.skipNodes;
        if (auto begun = stage.Value()->Begin(registry, types_, access, archetype, load, skip);
            !begun) {
            return Fail(begun.Error(), code);
        }

        // 집합 적용은 묶음의 층이 모두 올라간 뒤에 한다(ApplyBundles — 15.16절).
        auto staged = stage.Value()->Stage(transaction, nullptr, nullptr);
        if (!staged) {
            return Fail(staged.Error(), code);
        }

        layer.staged = staged.Value();
        layer.stage = Move(stage.Value());
        if (refreshed_.Get() != nullptr) {
            emptiedRequired_ = emptiedRequired_ || emptiedHooks_.emptied;
            if (auto moved = RelocateVanished(transaction, layer); !moved) {
                return moved;
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::RelocateVanished(ConstructionContext& transaction,
                                              const ExpandLayer& layer) noexcept {
    Array<ObjectHandle> imports(allocator_);
    for (const PrefabArchetypeGraph& graph : layer.archetype->Graphs()) {
        imports.Clear();
        if (!imports.TryReserve(graph.imports.Size())) {
            return Fail(ErrorCode::OutOfMemory);
        }

        for (const uint32 target : graph.imports) {
            (void)imports.TryPushBack(target == PrefabGraphImportNone ? ObjectHandle{}
                                                                      : layer.staged[target]);
        }

        const usize before = movedRoots_.Size();
        if (auto moved = RelocateVanishedComponents(
                allocator_, transaction, graph.body.View(),
                layer.staged.Slice(graph.firstNode, graph.nodeCount), imports.View(), &movedRoots_);
            !moved) {
            return Fail(moved.Error());
        }

        for (usize row = before; row < movedRoots_.Size(); ++row) {
            movedRoots_[row].vanished += graph.firstNode;
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::AppendDeclared(ObjectRegistry& registry,
                                            const ObjectAccessContext& access,
                                            Span<const RootRef<Object>> held) noexcept {
    HashMap<ObjectHandle, uint32> listed(allocator_);
    if (!listed.Reserve(nodes_.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < nodes_.Size(); ++node) {
        if (!listed.Insert(nodes_[node], static_cast<uint32>(node))) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    Array<ObjectHandle> reached(allocator_);
    for (const RootRef<Object>& root : held) {
        if (auto collected =
                registry.CollectInners(access, root.Handle(), InnerOrder::DepthFirst, reached);
            !collected) {
            return Fail(collected.Error());
        }
    }

    // 깊이 우선이라 Outer가 늘 앞에 온다.
    for (const ObjectHandle object : reached) {
        if (listed.Contains(object)) {
            continue;
        }

        auto outer = registry.GetOuter(access, object);
        const uint32* owner = outer ? listed.Find(outer.Value()) : nullptr;
        if (owner == nullptr) {
            return Contract("a new class subobject has no owner in the archetype");
        }

        DeclaredSubobjectValue parts[MaxClassSubobjects];
        auto read = registry.ReadDeclaredSubobjects(access, outer.Value(), parts);
        if (!read) {
            return Fail(read.Error());
        }

        PrefabNodeInfo info;
        info.kind = PrefabNodeKind::ClassSubobject;
        for (usize index = 0; index < read.Value(); ++index) {
            if (parts[index].object == object) {
                info.subobject = parts[index].id;
            }
        }

        if (info.subobject == Guid{}) {
            return Contract("an object made while loading the archetype is not a class subobject");
        }

        info.node = PrefabSubobjectNodeGuid(info_[*owner].node, info.subobject);
        // 추가 노드처럼 두어 나누기가 Outer의 단위에 넣게 한다.
        if (auto pushed = PushOutput(object, info, nodePaths_[*owner], ExpandAddedOutput, 0);
            !pushed) {
            return pushed;
        }

        if (!finalCleared_.TryPushBack(uint8{0}) ||
            !listed.Insert(object, static_cast<uint32>(nodes_.Size() - 1))) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::NoteReplacedRoots() noexcept {
    // 사라졌던 root를 클래스가 다시 선언했으면 그 주소의 override는 그 부분의 것이다.
    for (usize row = replacedRoots_.Size(); row > 0; --row) {
        const PrefabNodeAddress& from = replacedRoots_[row - 1].from;
        for (usize node = 0; node < nodes_.Size(); ++node) {
            if (info_[node].node == from.node &&
                IsSamePrefabPath(paths_[nodePaths_[node]].path.View(), from.instancePath.View())) {
                (void)replacedRoots_.TryRemoveAt(row - 1); // 줄이기는 할당하지 않는다
                break;
            }
        }
    }

    for (const ReplacedVanishedRoot& moved : movedRoots_) {
        PrefabReplacedRoot row(allocator_);
        if (!refreshed_->NodeAddress(moved.vanished, row.from)) {
            return Fail(ErrorCode::OutOfMemory);
        }

        usize root = 0;
        while (root < nodes_.Size() && nodes_[root] != moved.root) {
            ++root;
        }

        if (root == nodes_.Size()) {
            return Contract("the component that took over a removed root is not in the archetype");
        }

        row.to.node = info_[root].node;
        if (!row.to.instancePath.TryAppend(paths_[nodePaths_[root]].path.View())) {
            return Fail(ErrorCode::OutOfMemory);
        }

        // 앞서 이어받은 root가 이번에 사라졌으면 그 행도 새 root로 잇는다.
        for (PrefabReplacedRoot& earlier : replacedRoots_) {
            if (!IsSamePrefabAddress(earlier.to, row.from)) {
                continue;
            }

            earlier.to.node = row.to.node;
            earlier.to.instancePath.Clear();
            if (!earlier.to.instancePath.TryAppend(row.to.instancePath.View())) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }

        if (!replacedRoots_.TryPushBack(Move(row))) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<bool> PrefabExpander::TargetMayHoldSoftEntityIds(ConstructionContext& transaction,
                                                        const ExpandBundle& bundle,
                                                        uint32 address) const noexcept {
    const PrefabOverrideSet& set = *bundle.set;
    if (address > set.archetypeNodes) {
        const prefab_override_apply::AddedNodePlan& added =
            bundle.plan->added[address - set.archetypeNodes - 1];
        return Result<bool>::Success(added.known && MayHoldSoftEntityIds(added.lease));
    }

    const uint32 node = bundle.plan->nodes[address - 1];
    if (node == prefab_override_apply::MissingNode || node >= bundle.plan->archetypeCount) {
        return Result<bool>::Success(false);
    }

    const uint32 local = ExpandLocalLayer(*bundle.plan, node);
    const ExpandLayer& layer = layers_[bundle.firstLayer + local];
    const ObjectHandle handle = layer.staged[node - bundle.plan->layerStarts[local]];
    if (handle.IsNull()) {
        return Result<bool>::Success(false);
    }

    auto lease = transaction.AcquireType(handle);
    if (!lease) {
        return Result<bool>::Failure(lease.Error());
    }

    return Result<bool>::Success(MayHoldSoftEntityIds(lease.Value()));
}

Result<void> PrefabExpander::CheckFrameCollision(ConstructionContext& transaction) noexcept {
    // 펼친 주소 Entity → 그 값을 가진 층 번호다(여러 층이면 ExpandNoBundle).
    HashMap<Guid, uint32> outer(allocator_);
    for (usize index = 0; index < layers_.Size(); ++index) {
        const ExpandLayer& layer = layers_[index];
        const PrefabArchetype& archetype = *layer.archetype;
        for (uint32 node = 0; node < archetype.NodeCount(); ++node) {
            const Guid entity =
                DerivePrefabAddressEntity(ExpandEntityPrefix(layer), archetype.NodeEntity(node));
            uint32* existing = outer.Find(entity);
            if (existing != nullptr) {
                *existing = *existing == index ? *existing : ExpandNoBundle;
            } else if (!outer.Insert(entity, static_cast<uint32>(index))) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }
    }

    for (const ExpandBundle& bundle : bundles_) {
        if (bundle.attach == Guid{}) {
            continue;
        }

        // F_N(다시 매기기 from 후보 — 주 층 노드 Entity, 추가 중첩 층 노드 Derive(G, Entity), 추가
        // 노드 NodeGuid — 15.17·15.22절)와 바깥 집합 O(본문 층·다른 묶음의 펼친 주소 Entity — 자기
        // 묶음 층은 뺀다)의 첫 공통 값이다. 노드 종류를 가리지 않는다(보수적 — 저장된 Actor
        // Entity와만 겹칠 수 있다).
        const uint32 own = bundle.firstLayer;
        const uint32 ownEnd = bundle.firstLayer + bundle.layerCount;
        const PrefabArchetype& main = *layers_[own].archetype;
        const PrefabOverrideSet& set = *bundle.set;
        Guid shared;
        bool collides = false;
        auto test = [&](const Guid& value) noexcept {
            const uint32* found = outer.Find(value);
            if (!collides && found != nullptr && (*found < own || *found >= ownEnd)) {
                shared = value;
                collides = true;
            }
        };
        for (uint32 local = 0; local < bundle.layerCount; ++local) {
            const ExpandLayer& member = layers_[own + local];
            for (uint32 node = 0; node < member.archetype->NodeCount(); ++node) {
                const Guid entity = member.archetype->NodeEntity(node);
                test(member.attach == Guid{} ? entity
                                             : DerivePrefabEntityId(member.attach, entity));
            }
        }

        for (uint32 index = 0; index < set.added.Size(); ++index) {
            test(set.addresses[set.archetypeNodes + index].node);
        }

        if (!collides) {
            continue;
        }

        // SoftEntityId를 담을 수 있는 항목이 있을 때만 실패한다(색 하나 바꾼 override는 통과).
        bool holds = false;
        for (usize index = 0; index < set.values.Size() && !holds; ++index) {
            auto target =
                TargetMayHoldSoftEntityIds(transaction, bundle, set.values[index].address);
            if (!target) {
                return Fail(target.Error());
            }

            holds = target.Value();
        }

        for (usize index = 0; index < set.keys.Size() && !holds; ++index) {
            auto target = TargetMayHoldSoftEntityIds(transaction, bundle, set.keys[index].address);
            if (!target) {
                return Fail(target.Error());
            }

            holds = target.Value();
        }

        for (uint32 index = 0; index < set.added.Size() && !holds; ++index) {
            auto target =
                TargetMayHoldSoftEntityIds(transaction, bundle, set.archetypeNodes + index + 1);
            if (!target) {
                return Fail(target.Error());
            }

            holds = target.Value();
        }

        if (holds) {
            Log::Error(LogPrefabExpand,
                       "Prefab {Prefab}: nested prefab {Nested} (instance {InstanceHigh}:"
                       "{InstanceLow}) shares node ids with the prefab that overrides it (first "
                       "shared id {High}:{Low}); its overrides could point at the wrong node",
                       Asset().value, main.Asset().value, bundle.attach.high, bundle.attach.low,
                       shared.high, shared.low);
            return Fail(ErrorCode::Unsupported, AssetDiagnosticCode::PrefabDuplicateNodeGuid);
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::ApplyBundles(ObjectRegistry& registry,
                                          const ObjectAccessContext& access,
                                          ConstructionContext& transaction) noexcept {
    for (ExpandBundle& bundle : bundles_) {
        for (uint32 layer = 0; layer < bundle.layerCount; ++layer) {
            if (!bundle.stagedNodes.TryAppend(layers_[bundle.firstLayer + layer].staged)) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }

        auto apply = UniquePtr<prefab_override_apply::OverrideApply>::TryMake(
            allocator_, allocator_, registry, access, *bundle.plan, bundle.nodeInfo.View(),
            PrefabSpawnSkippedFlags, Cooked(), nullptr, &bundle.issues);
        if (!apply) {
            return Fail(apply.Error());
        }

        bundle.apply = Move(apply.Value());
        if (auto applied = bundle.apply->ApplyStaged(transaction, bundle.stagedNodes.View());
            !applied) {
            return Fail(applied.Error(), bundle.apply->FailureCode());
        }

        if (bundle.plan->skip.IsEmpty()) {
            continue;
        }

        for (uint32 layer = 0; layer < bundle.layerCount; ++layer) {
            const ExpandLayer& staged = layers_[bundle.firstLayer + layer];
            if (staged.stage.Get() == nullptr) {
                continue;
            }

            if (auto reported = bundle.apply->ReportBodyReferences(*staged.stage, layer);
                !reported) {
                return Fail(reported.Error());
            }
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::RemapAddedLayers(ConstructionContext& transaction) noexcept {
    Array<EntityRemap> issued(allocator_);
    for (const ExpandLayer& layer : layers_) {
        if (layer.attach == Guid{}) {
            continue;
        }

        ExpandLayerRemap remap;
        remap.layer = &layer;
        EntityRemapCallbacks callbacks;
        callbacks.issue = &ExpandIssueUnderLayer;
        callbacks.deriveExpanded = &ExpandShiftMissingIntoLayer;
        callbacks.user = &remap;
        if (auto remapped =
                RemapStagedEntities(transaction, types_, layer.staged, callbacks, issued);
            !remapped) {
            return Fail(remapped.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::RemapBundles(ConstructionContext& transaction) noexcept {
    Array<EntityRemap> issued(allocator_);
    for (const ExpandBundle& bundle : bundles_) {
        if (bundle.attach == Guid{}) {
            continue;
        }

        ExpandBundleRemap remap;
        remap.bundle = &bundle;
        remap.layers = layers_.Data();
        EntityRemapCallbacks callbacks;
        callbacks.issue = &ExpandIssueUnderAttach;
        callbacks.deriveExpanded = &ExpandAddMissingEntities;
        callbacks.cleared = &ExpandReportBundleCleared;
        callbacks.user = &remap;
        if (auto remapped = RemapStagedEntities(transaction, types_, bundle.apply->EffectiveNodes(),
                                                callbacks, issued);
            !remapped) {
            return Fail(remapped.Error());
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::PushOutput(ObjectHandle handle, const PrefabNodeInfo& info,
                                        uint32 path, uint32 layer, uint32 graph) noexcept {
    const PrefabArchetypePath& row = paths_[path];
    if (!nodes_.TryPushBack(handle) || !info_.TryPushBack(info) || !nodePaths_.TryPushBack(path) ||
        !entities_.TryPushBack(DerivePrefabAddressEntity(ExpandRowEntityPath(row), info.node)) ||
        !keys_.TryPushBack(DerivePrefabAddressEntity(row.path.View(), info.node)) ||
        !outputLayers_.TryPushBack(layer) || !outputGraphs_.TryPushBack(graph)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::PartitionOutput(ObjectRegistry& registry,
                                             const ObjectAccessContext& access) noexcept {
    const usize count = nodes_.Size();
    graphStarts_.Clear();
    if (count == 0) {
        return Result<void>::Success();
    }

    // 1. 단위: 층 원형 그래프마다 하나(층 노드는 층 순서로 이어 나온다), 추가 노드는 Outer의
    // 단위이고 Outer가 펼침에 없는 추가 노드(최상위 추가 Actor)는 새 단위다. 선언 subobject는 소유
    // 노드(Outer)를 따른다. 단위 크기는 묶기 전에 센다(추가 노드는 층 노드 뒤에 나오므로 노드
    // 순서로 묶으면 닫은 앞 그래프에 뒤늦게 붙는다 — 16.38.1절 E2).
    HashMap<ObjectHandle, uint32> index(allocator_);
    Array<uint32> unitOf(allocator_);
    Array<uint32> unitSizes(allocator_);
    Array<AssetId> unitPrefabs(allocator_);
    if (!index.Reserve(count) || !unitOf.TryResize(count)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < count; ++node) {
        if (!index.Insert(nodes_[node], static_cast<uint32>(node))) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    uint32 lastLayer = ExpandAddedOutput;
    uint32 lastGraph = 0;
    uint32 lastUnit = 0;
    for (usize node = 0; node < count; ++node) {
        uint32 unit = 0;
        bool fresh = false;
        AssetId prefab = Asset();
        if (outputLayers_[node] != ExpandAddedOutput) {
            fresh = unitSizes.IsEmpty() || outputLayers_[node] != lastLayer ||
                    outputGraphs_[node] != lastGraph;
            unit = fresh ? static_cast<uint32>(unitSizes.Size()) : lastUnit;
            lastLayer = outputLayers_[node];
            lastGraph = outputGraphs_[node];
            lastUnit = unit;
            prefab = layers_[outputLayers_[node]].archetype->Asset();
        } else {
            auto outer = registry.GetOuter(access, nodes_[node]);
            if (!outer) {
                return Fail(outer.Error());
            }

            const uint32* found = outer.Value().IsNull() ? nullptr : index.Find(outer.Value());
            if (found != nullptr && *found >= node) {
                return Contract("an added node comes before its outer in the expanded order");
            }

            fresh = found == nullptr;
            unit = fresh ? static_cast<uint32>(unitSizes.Size()) : unitOf[*found];
        }

        if (fresh && (!unitSizes.TryPushBack(0) || !unitPrefabs.TryPushBack(prefab))) {
            return Fail(ErrorCode::OutOfMemory);
        }

        unitOf[node] = unit;
        ++unitSizes[unit];
    }

    // 2. 탐욕 묶기: 단위를 순서대로 지금 그래프에 더해 MaxPrefabNodes 이하면 더하고 넘으면 새
    // 그래프를 연다. 단위 하나가 한도를 넘으면 나눌 수 없다.
    Array<uint32> graphOf(allocator_);
    if (!graphOf.TryResize(unitSizes.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    uint32 graph = 0;
    uint32 filled = 0;
    for (usize unit = 0; unit < unitSizes.Size(); ++unit) {
        if (unitSizes[unit] > MaxPrefabNodes) {
            Log::Error(LogPrefabExpand,
                       "Prefab {Prefab} expansion has a unit of {Count} nodes from prefab "
                       "{Layer} (one layer graph and the nodes added to it), more than the graph "
                       "node limit {Limit}",
                       Asset().value, unitSizes[unit], unitPrefabs[unit].value, MaxPrefabNodes);
            return Fail(ErrorCode::CapacityExceeded, AssetDiagnosticCode::PrefabNodeLimit);
        }

        if (filled + unitSizes[unit] > MaxPrefabNodes) {
            ++graph;
            filled = 0;
        }

        filled += unitSizes[unit];
        graphOf[unit] = graph;
    }

    const uint32 graphCount = graph + 1;
    if (graphCount > MaxPrefabGraphs) {
        return Contract("the expansion splits into more graphs than MaxPrefabGraphs");
    }

    if (!graphStarts_.TryReserve(graphCount)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    // 그래프 하나면 펼친 순서 그대로다(byte·키 불변).
    if (graphCount == 1) {
        (void)graphStarts_.TryPushBack(0);
        return Result<void>::Success();
    }

    // 3. 안정 분할: 그래프 순으로 놓고 그래프 안은 펼친 순서를 지킨다(Outer가 앞이라는 조건이
    // 그대로 선다). 노드 번호를 쓰는 칸을 같은 순열로 옮긴다.
    Array<uint32> order(allocator_);
    if (!order.TryReserve(count)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (uint32 at = 0; at < graphCount; ++at) {
        (void)graphStarts_.TryPushBack(static_cast<uint32>(order.Size()));
        for (usize node = 0; node < count; ++node) {
            if (graphOf[unitOf[node]] == at) {
                (void)order.TryPushBack(static_cast<uint32>(node));
            }
        }
    }

    const Span<const uint32> moves = order.View();
    if (!ExpandPermute(allocator_, nodes_, moves) || !ExpandPermute(allocator_, info_, moves) ||
        !ExpandPermute(allocator_, nodePaths_, moves) ||
        !ExpandPermute(allocator_, entities_, moves) || !ExpandPermute(allocator_, keys_, moves) ||
        !ExpandPermute(allocator_, finalCleared_, moves)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::CollectOutput() noexcept {
    // 펼친 노드 순서 = 층 순서(본문 층, 묶음마다 주 층 노드 → 추가 노드 주소 순 — 추가 Object
    // 바로 뒤에 그 선언 subobject, 15.16·15.20절). 만들지 않은 노드는 뺀다.
    for (usize index = 0; index < layers_.Size(); ++index) {
        const ExpandLayer& layer = layers_[index];
        if (layer.bundle != ExpandNoBundle) {
            // 묶음은 첫 층에서 한 번에 모은다.
            const ExpandBundle& bundle = bundles_[layer.bundle];
            if (bundle.firstLayer == index) {
                if (auto collected = CollectBundleOutput(bundle); !collected) {
                    return collected;
                }
            }

            continue;
        }

        const PrefabArchetype& archetype = *layer.archetype;
        for (uint32 node = 0; node < archetype.NodeCount(); ++node) {
            if (auto pushed =
                    PushOutput(layer.staged[node], archetype.NodeInfo()[node],
                               layer.paths[archetype.NodePaths()[node]], static_cast<uint32>(index),
                               ExpandGraphOf(archetype, node));
                !pushed) {
                return pushed;
            }
        }

        for (const uint32 root : archetype.Roots()) {
            if (!roots_.TryPushBack(layer.staged[root])) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }
    }

    return CheckOutputEntities();
}

Result<void> PrefabExpander::CheckOutputEntities() const noexcept {
    // 틀이 없으면 Entity가 주소 열쇠와 같아 원형 해석의 주소 겹침 검사가 맡는다.
    bool framed = false;
    for (const PrefabArchetypePath& row : paths_) {
        framed = framed || !row.entityPath.IsEmpty();
    }

    if (!framed) {
        return Result<void>::Success();
    }

    HashSet<Guid> seen(allocator_);
    if (!seen.Reserve(entities_.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < entities_.Size(); ++index) {
        auto added = seen.Add(entities_[index]);
        if (!added) {
            return Fail(added.Error());
        }

        // 두 중첩 배치의 틀이 겹치면 다른 주소의 노드가 같은 Entity를 받는다(16.33.2절 O3).
        if (added.Value() == InsertOutcome::AlreadyPresent) {
            Log::Error(LogPrefabExpand,
                       "Prefab {Prefab} expands two nodes to the same entity (node {NodeHigh}:"
                       "{NodeLow}); the entity frames of its nested placements overlap",
                       Asset().value, info_[index].node.high, info_[index].node.low);
            return Fail(ErrorCode::InvalidArgument, AssetDiagnosticCode::PrefabDuplicateNodeGuid);
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::CollectBundleOutput(const ExpandBundle& bundle) noexcept {
    const prefab_override_apply::OverridePlan& plan = *bundle.plan;
    const Span<const ObjectHandle> effective = bundle.apply->EffectiveNodes();
    for (uint32 local = 0; local < bundle.layerCount; ++local) {
        const ExpandLayer& member = layers_[bundle.firstLayer + local];
        const PrefabArchetype& archetype = *member.archetype;
        const uint32 start = plan.layerStarts[local];
        for (uint32 node = 0; node < archetype.NodeCount(); ++node) {
            const ObjectHandle handle = effective[start + node];
            if (handle.IsNull()) {
                continue;
            }

            if (auto pushed = PushOutput(handle, archetype.NodeInfo()[node],
                                         member.paths[archetype.NodePaths()[node]],
                                         bundle.firstLayer + local, ExpandGraphOf(archetype, node));
                !pushed) {
                return pushed;
            }
        }
    }

    const PrefabOverrideSet& set = *bundle.set;
    const uint32 mainPath = layers_[bundle.firstLayer].paths[0];
    // DeclaredSubobject 항목이 있는 자리는 그 항목의 주소 NodeGuid를 쓴다(항목 진단의 노드와
    // 같게 — 15.21절). 키는 파생 NodeGuid(소유 Object NodeGuid, SubobjectGuid)다. 검증이 parent를
    // 자기보다 앞 추가 Object 주소로 보장한다.
    HashMap<Guid, Guid> entryGuids(allocator_);
    for (uint32 index = 0; index < set.added.Size(); ++index) {
        const PrefabAddedNode& added = set.added[index];
        if (added.kind != PrefabAddedNodeKind::DeclaredSubobject) {
            continue;
        }

        if (added.parent == 0 || added.parent > set.addresses.Size()) {
            return Contract("a declared subobject entry has no owner address");
        }

        const Guid derived =
            PrefabSubobjectNodeGuid(set.addresses[added.parent - 1].node, added.subobject);
        if (!entryGuids.Insert(derived, set.addresses[set.archetypeNodes + index].node)) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    for (uint32 index = 0; index < set.added.Size(); ++index) {
        const ObjectHandle handle = bundle.apply->AddedNodes()[index];
        // 선언 subobject 항목은 소유 추가 Object 뒤에 이미 둔다(같은 handle).
        if (handle.IsNull() || set.added[index].kind != PrefabAddedNodeKind::Object) {
            continue;
        }

        const Guid node = set.addresses[set.archetypeNodes + index].node;
        PrefabNodeInfo info;
        info.node = node;
        info.kind = PrefabNodeKind::Object;
        if (auto pushed = PushOutput(handle, info, mainPath, ExpandAddedOutput, 0); !pushed) {
            return pushed;
        }

        const Span<const ObjectHandle> declared = bundle.apply->AddedSubobjects(index);
        const Span<const SubobjectSchema> schema = plan.added[index].lease.Schema().subobjects;
        if (declared.Size() > schema.Size()) {
            return Contract("an added node made more declared subobjects than its class has");
        }

        for (usize slot = 0; slot < declared.Size(); ++slot) {
            PrefabNodeInfo inner;
            inner.subobject = schema[slot].id;
            const Guid derived = PrefabSubobjectNodeGuid(node, inner.subobject);
            const Guid* entry = entryGuids.Find(derived);
            inner.node = entry != nullptr ? *entry : derived;
            inner.kind = PrefabNodeKind::ClassSubobject;
            if (auto pushed = PushOutput(declared[slot], inner, mainPath, ExpandAddedOutput, 0);
                !pushed) {
                return pushed;
            }
        }
    }

    for (const uint32 root : plan.roots) {
        if (!roots_.TryPushBack(effective[root])) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::RunFinalCheck(ConstructionContext& transaction) noexcept {
    // 펼친 Actor의 주소 Entity가 아닌 SoftEntityId 값을 비운다(15.16절 5 — Cooked도 진단만).
    if (!finalCleared_.TryResize(nodes_.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    EntityRemapCallbacks callbacks;
    callbacks.issue = &ExpandIssueSame;
    callbacks.cleared = &ExpandMarkFinalCleared;
    callbacks.user = &finalCleared_;
    callbacks.clearUnmatched = true;
    Array<EntityRemap> issued(allocator_);
    if (auto remapped = RemapStagedEntities(transaction, types_, nodes_.View(), callbacks, issued);
        !remapped) {
        return Fail(remapped.Error());
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::CheckCrossReferences() const noexcept {
    const Span<const PrefabCrossReference> rows = input_.crossReferences.View();
    if (rows.IsEmpty()) {
        return Result<void>::Success();
    }

    // 본문 층은 삭제가 없어 referrer가 곧 staged·펼친 노드 번호다(본문 층이 맨 앞).
    if (body_.Get() == nullptr) {
        return Contract("reference rows need a body to hold them");
    }

    const uint32 bodyNodes = body_->NodeCount();
    for (const PrefabCrossReference& row : rows) {
        if (row.referrer >= bodyNodes) {
            return Contract("a reference row names a referrer outside the body");
        }

        if (row.path.IsEmpty() || row.path.Size() > MaxPropertyPathSteps) {
            return Contract("a reference row path has no steps or too many");
        }

        for (const LevelExpandedReferenceStep& step : row.path) {
            if (!step.indexed && step.index != 0) {
                return Contract("a reference row path step is not canonical");
            }
        }

        if (row.target.instancePath.IsEmpty() ||
            row.target.instancePath.Size() > MaxPrefabNestingDepth) {
            return Contract("a reference row target path is empty or too deep");
        }

        bool nested = false;
        for (const PrefabPlacement& placement : input_.nested) {
            nested = nested || placement.instanceGuid == row.target.instancePath[0];
        }

        if (!nested) {
            return Contract("a reference row target does not start at a nested placement");
        }
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::OnRowIssue(void* user, AssetDiagnosticCode code, usize row) noexcept {
    auto& self = *static_cast<PrefabExpander*>(user);
    const uint32 referrer = self.input_.crossReferences[row].referrer;
    PrefabArchetypeIssue entry;
    entry.layer = PrefabArchetypeLayer{self.Asset(), self.nodePaths_[referrer]};
    entry.issue.code = code;
    entry.issue.kind = PrefabOverrideEntryKind::CrossReference;
    entry.issue.entry = static_cast<uint32>(row);
    entry.issue.node = self.info_[referrer].node;
    if (!self.rowIssues_.TryPushBack(entry)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::WriteCrossReferences(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  ConstructionContext& transaction) noexcept {
    const Span<const PrefabCrossReference> rows = input_.crossReferences.View();
    if (auto prepared = rows_.Prepare(rows); !prepared) {
        return prepared;
    }

    if (rows.IsEmpty()) {
        return Result<void>::Success();
    }

    // 펼친 노드 표다(주소 열쇠 → 펼친 노드 번호 — 추가 노드·추가 중첩 층 노드도 담는다. 행 대상은
    // 주소라 Entity가 아니라 주소 열쇠로 찾는다, Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md
    // 16.33.2절 O3).
    HashMap<Guid, uint32> addressed(allocator_);
    if (!addressed.Reserve(keys_.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < keys_.Size(); ++node) {
        if (addressed.Find(keys_[node]) != nullptr) {
            return Contract("two expanded nodes share an address entity");
        }

        if (!addressed.Insert(keys_[node], static_cast<uint32>(node))) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    // 펼친 별칭 색인이다(from 주소 Entity → 그 열쇠 사슬의 첫 aliases_ 번호, aliasNext가 같은
    // 열쇠의 다음 번호 — 16.32.6절 교차 행 대상, 합성 주소는 한 열쇠에 여럿이다).
    constexpr uint32 chainEnd = PrefabArchetype::AliasChainEnd;
    HashMap<Guid, uint32> aliased(allocator_);
    Array<uint32> aliasNext(allocator_);
    if (!aliased.Reserve(aliases_.Size()) || !aliasNext.TryReserve(aliases_.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (usize index = 0; index < aliases_.Size(); ++index) {
        const PrefabNodeAddress& from = aliases_[index].from;
        const uint32 row = static_cast<uint32>(index);
        (void)aliasNext.TryPushBack(chainEnd);
        auto inserted =
            aliased.Insert(DerivePrefabAddressEntity(from.instancePath.View(), from.node), row);
        if (!inserted) {
            return Fail(ErrorCode::OutOfMemory);
        }

        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            uint32 last =
                *aliased.Find(DerivePrefabAddressEntity(from.instancePath.View(), from.node));
            while (aliasNext[last] != chainEnd) {
                last = aliasNext[last];
            }

            aliasNext[last] = row;
        }
    }

    // 주소 Entity 표에 없으면 펼친 별칭으로 한 번 더 찾는다(from이 대상과 같을 때만).
    auto findTarget = [&](const PrefabNodeAddress& target) noexcept -> const uint32* {
        const Guid key = DerivePrefabAddressEntity(target.instancePath.View(), target.node);
        if (const uint32* found = addressed.Find(key); found != nullptr) {
            return found;
        }

        const uint32* first = aliased.Find(key);
        for (uint32 at = first != nullptr ? *first : chainEnd; at != chainEnd; at = aliasNext[at]) {
            const PrefabArchetypePartAlias& row = aliases_[at];
            if (row.from.node == target.node &&
                SamePrefabInstancePath(row.from.instancePath.View(), target.instancePath.View())) {
                return addressed.Find(
                    DerivePrefabAddressEntity(row.to.instancePath.View(), row.to.node));
            }
        }

        return nullptr;
    };

    // 대상 찾기와 분류(지운 대상은 null — 공용 부품이 진단한다), 그 뒤 강한 자리(staged 간선).
    for (usize index = 0; index < rows.Size(); ++index) {
        const PrefabCrossReference& row = rows[index];
        const uint32* found = findTarget(row.target);
        const ObjectHandle target = found != nullptr ? nodes_[*found] : ObjectHandle{};
        if (auto classified =
                rows_.Classify(transaction, registry, access, index, nodes_[row.referrer], target);
            !classified) {
            return classified;
        }
    }

    return rows_.WriteStrong(registry, access, transaction);
}

Result<void> PrefabExpander::CheckNodeSet(ObjectRegistry& registry,
                                          const ObjectAccessContext& access,
                                          Span<const RootRef<Object>> held) noexcept {
    // 안전장치(15.17절): 펼친 root들과 그 Inner 합이 펼친 노드 집합과 같아야 한다(빠진 객체는
    // 인코딩에서 조용히 빠진다).
    HashSet<ObjectHandle> listed(allocator_);
    if (!listed.Reserve(nodes_.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (const ObjectHandle node : nodes_) {
        if (!listed.Add(node)) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    Array<ObjectHandle> reached(allocator_);
    for (const RootRef<Object>& root : held) {
        if (!reached.TryPushBack(root.Handle())) {
            return Fail(ErrorCode::OutOfMemory);
        }

        if (auto collected =
                registry.CollectInners(access, root.Handle(), InnerOrder::DepthFirst, reached);
            !collected) {
            return Fail(collected.Error());
        }
    }

    bool same = reached.Size() == nodes_.Size();
    for (usize index = 0; same && index < reached.Size(); ++index) {
        same = listed.Contains(reached[index]);
    }

    if (!same) {
        Log::Error(LogPrefabExpand,
                   "Prefab {Prefab} expansion reached {Reached} objects from its roots but lists "
                   "{Listed} nodes",
                   Asset().value, reached.Size(), nodes_.Size());
        return Fail(ErrorCode::InvalidArgument);
    }

    return Result<void>::Success();
}

uint32 PrefabExpander::BundleNodePath(const ExpandBundle& bundle, uint32 node) const noexcept {
    const prefab_override_apply::OverridePlan& plan = *bundle.plan;
    if (node == prefab_override_apply::MissingNode || node >= plan.archetypeCount) {
        return layers_[bundle.firstLayer].paths[0];
    }

    const uint32 local = ExpandLocalLayer(plan, node);
    const ExpandLayer& layer = layers_[bundle.firstLayer + local];
    return layer.paths[layer.archetype->NodePaths()[node - plan.layerStarts[local]]];
}

Result<void> PrefabExpander::CollectIssues() noexcept {
    // 진단 귀속(15.20절): asset은 펼친 prefab, path는 진단 노드의 펼친 경로 번호다.
    Array<PrefabOverrideIssue> logged(allocator_);
    auto add = [&](const PrefabOverrideIssue& issue, uint32 path) noexcept {
        PrefabArchetypeIssue entry;
        entry.layer = PrefabArchetypeLayer{Asset(), path};
        entry.issue = issue;
        return issues_.TryPushBack(entry).IsOk() && logged.TryPushBack(issue).IsOk();
    };
    for (const ExpandBundle& bundle : bundles_) {
        const Span<const PrefabOverrideIssue> issues = bundle.issues.View();
        if (issues.IsEmpty()) {
            continue;
        }

        // 적용 문맥은 Registry와 함께 놓았으므로 진단 노드 번호는 묶음 칸에 옮겨 둔 값이다.
        if (bundle.issueNodes.Size() != issues.Size()) {
            return Contract("override issues and their nodes differ in length");
        }

        for (usize index = 0; index < issues.Size(); ++index) {
            if (!add(issues[index], BundleNodePath(bundle, bundle.issueNodes[index]))) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }
    }

    for (usize node = 0; node < finalCleared_.Size(); ++node) {
        if (finalCleared_[node] == 0) {
            continue;
        }

        PrefabOverrideIssue issue;
        issue.code = AssetDiagnosticCode::PrefabReferenceToRemovedNode;
        issue.kind = PrefabOverrideEntryKind::Removed;
        issue.entry = PrefabOverrideBodyEntry;
        issue.node = info_[node].node;
        if (!add(issue, nodePaths_[node])) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    // 행 진단은 행 번호 순이다(분류·강한 쓰기·weak 단계 순서와 무관 — 행마다 진단은 하나다).
    rowIssues_.Sort(
        [](const PrefabArchetypeIssue& left, const PrefabArchetypeIssue& right) noexcept {
            return left.issue.entry < right.issue.entry;
        });
    for (const PrefabArchetypeIssue& row : rowIssues_) {
        if (!add(row.issue, row.layer.path)) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    // 해석 한 번에 (종류, 코드)마다 Warning 한 줄이다(15.16절).
    LogPrefabOverrideIssues(Asset(), logged.View());
    return Result<void>::Success();
}

// 후위 해석 문맥이다: AssetId → 항목 번호와 항목마다 원형(해석 전 null)이다.
struct ExpandResolveTable {
    HashMap<Guid, uint32>* index = nullptr;
    Array<SharedPtr<const PrefabArchetype>>* archetypes = nullptr;
};

const PrefabArchetype* ExpandFindResolved(void* user, AssetId asset) noexcept {
    const auto& table = *static_cast<const ExpandResolveTable*>(user);
    const uint32* found = table.index->Find(asset.value);
    return found != nullptr ? (*table.archetypes)[*found].Get() : nullptr;
}

// 항목 input의 자식 AssetId를 out에 더한다(기준, nested prefab, 집합들의 NestedInstance prefab).
bool ExpandAppendChildren(const PrefabArchetypeInput& input, Array<AssetId>& out) noexcept {
    auto addSet = [&](const PrefabOverrideSet& set) noexcept {
        for (const PrefabAddedNode& node : set.added) {
            if (node.kind == PrefabAddedNodeKind::NestedInstance &&
                !out.TryPushBack(node.prefab.asset)) {
                return false;
            }
        }

        return true;
    };
    if (!input.base.IsNull() && !out.TryPushBack(input.base)) {
        return false;
    }

    if (!addSet(input.overrides)) {
        return false;
    }

    for (const PrefabPlacement& nested : input.nested) {
        if (!out.TryPushBack(nested.prefab.asset) || !addSet(nested.overrides)) {
            return false;
        }
    }

    return true;
}

} // namespace

Result<void> ResolvePrefabResolveInput(Allocator& allocator, TypeRegistry& types,
                                       ClassDefaultsConfiguration configuration,
                                       PrefabResolveInput&& input, PrefabResolveOutput& out,
                                       AssetDiagnostic* failure) noexcept {
    using Archetype = SharedPtr<const PrefabArchetype>;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    out.root = Archetype();
    out.resolved.Clear();
    const AssetId rootAsset = input.root;
    auto contract = [&](AssetId asset, const char* what) noexcept {
        Log::Error(LogPrefabExpand, "Prefab {Prefab} resolve input is malformed: {What}",
                   asset.value, what);
        return ExpandFail<void>(failure, ErrorCode::InvalidArgument, asset);
    };

    if (input.entries.IsEmpty()) {
        return contract(rootAsset, "it has no entries");
    }

    HashMap<Guid, uint32> index(allocator);
    Array<Archetype> archetypes(allocator);
    // 항목 상태다: 0 = 아직, 1 = 스택에 있음, 2 = 해석함.
    constexpr uint8 Open = 1;
    constexpr uint8 Done = 2;
    Array<uint8> state(allocator);
    Array<Archetype> resolved(allocator);
    if (!index.Reserve(input.entries.Size()) || !archetypes.TryResize(input.entries.Size()) ||
        !state.TryResize(input.entries.Size())) {
        return ExpandFail<void>(failure, ErrorCode::OutOfMemory, rootAsset);
    }

    for (uint32 entry = 0; entry < input.entries.Size(); ++entry) {
        if (!index.Insert(input.entries[entry].asset.value, entry)) {
            return ExpandFail<void>(failure, ErrorCode::OutOfMemory, rootAsset);
        }
    }

    ExpandResolveTable table{&index, &archetypes};
    // 명시 스택 깊이 우선(자식 먼저). 걷기가 순환을 거부했으므로 스택에 있는 항목을 다시 만나지
    // 않는다(만나면 계약 위반).
    Array<uint32> stack(allocator);
    Array<AssetId> children(allocator);
    if (!stack.TryPushBack(0u)) {
        return ExpandFail<void>(failure, ErrorCode::OutOfMemory, rootAsset);
    }

    state[0] = Open;
    while (!stack.IsEmpty()) {
        const uint32 current = stack[stack.Size() - 1];
        PrefabResolveEntry& entry = input.entries[current];
        // 캐시 원형은 그대로 쓴다(자식으로 내려가지 않는다).
        if (entry.archetype.Get() != nullptr) {
            if (entry.archetype->Configuration() != configuration) {
                return contract(entry.asset, "a cached archetype has another configuration");
            }

            archetypes[current] = entry.archetype;
            state[current] = Done;
            (void)stack.TryPopBack();
            continue;
        }

        if (entry.input.Get() == nullptr) {
            return contract(entry.asset, "an entry has neither an archetype nor an input");
        }

        // 아직 해석하지 않은 자식이 있으면 먼저 내려간다.
        children.Clear();
        if (!ExpandAppendChildren(*entry.input, children)) {
            return ExpandFail<void>(failure, ErrorCode::OutOfMemory, entry.asset);
        }

        bool descended = false;
        for (const AssetId child : children) {
            const uint32* found = index.Find(child.value);
            if (found == nullptr) {
                return contract(entry.asset, "a child prefab has no entry");
            }

            if (state[*found] == Done) {
                continue;
            }

            if (state[*found] == Open) {
                return contract(entry.asset, "the entries form a cycle");
            }

            if (!stack.TryPushBack(*found)) {
                return ExpandFail<void>(failure, ErrorCode::OutOfMemory, entry.asset);
            }

            state[*found] = Open;
            descended = true;
            break;
        }

        if (descended) {
            continue;
        }

        auto resolveEntry = [&]() noexcept -> Result<Archetype> {
            // 사라진 선언 부분은 여기서 한 번 정리한다. 뒤의 단계는 그런 노드를 만나지 않는다.
            if (auto refreshed = RefreshVanishedPrefabInput(allocator, types, configuration,
                                                            input.names, *entry.input, failure);
                !refreshed) {
                return Result<Archetype>::Failure(refreshed.Error());
            }

            if (!HasPrefabComposition(*entry.input)) {
                return ResolvePrefabArchetype(allocator, types, configuration, Move(*entry.input),
                                              failure);
            }

            PrefabExpander expander(allocator, types, configuration, input.names, *entry.input,
                                    &ExpandFindResolved, &table, failure);
            return expander.Run();
        };
        auto made = resolveEntry();
        if (!made) {
            return ExpandForward<void>(failure, made.Error(), entry.asset);
        }

        if (!resolved.TryPushBack(made.Value())) {
            return ExpandFail<void>(failure, ErrorCode::OutOfMemory, entry.asset);
        }

        archetypes[current] = Move(made.Value());
        state[current] = Done;
        (void)stack.TryPopBack();
    }

    out.root = archetypes[0];
    out.resolved = Move(resolved);
    return Result<void>::Success();
}

Result<SharedPtr<const PrefabArchetype>>
MakePrefabLayeredArchetype(Allocator& allocator, TypeRegistry& types, NamePool* names,
                           const SharedPtr<const PrefabArchetype>& base,
                           const PrefabOverrideSet& set,
                           Span<const SharedPtr<const PrefabArchetype>> nested,
                           Array<AssetLease>* leases, AssetDiagnostic* failure) noexcept {
    using Archetype = SharedPtr<const PrefabArchetype>;
    using Out = Result<Archetype>;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    const AssetId baseAsset = base.Get() != nullptr ? base->Asset() : AssetId{};
    auto contract = [&](const char* what) noexcept {
        Log::Error(LogPrefabExpand, "Prefab {Prefab} layered archetype input is malformed: {What}",
                   baseAsset.value, StringView(what));
        return ExpandFail<Archetype>(failure, ErrorCode::InvalidArgument, baseAsset);
    };

    if (base.Get() == nullptr || names == nullptr) {
        return contract("the base archetype or the name pool is missing");
    }

    // 기준·층은 같은 구성의 평범한 원형이다(Cooked도 받는다 — 16.37.3절 B9 2).
    const ClassDefaultsConfiguration configuration = base->Configuration();
    if (!base->LayeredNested().IsEmpty()) {
        return contract("the base is a layered archetype");
    }

    // 집합 검증(ValidatePrefabOverrideSet) 전에도 부르므로 추가 노드 주소 색인 범위를 먼저 본다.
    if (set.addresses.Size() < static_cast<usize>(set.archetypeNodes) + set.added.Size()) {
        return contract("the overrides' address table is shorter than its added nodes");
    }

    // 뿌리 입력: 기준 표지(asset·키)를 지니고 뼈대 집합(NestedInstance 추가 노드만)을 담는다.
    auto rootInput = UniquePtr<PrefabArchetypeInput>::TryMake(allocator, allocator);
    if (!rootInput) {
        return ExpandFail<Archetype>(failure, ErrorCode::OutOfMemory, baseAsset);
    }

    PrefabArchetypeInput& root = *rootInput.Value();
    root.asset = baseAsset;
    root.resolvedRevision = base->ResolvedRevision();
    root.base = baseAsset;
    root.layeredBase = base;
    PrefabOverrideSet& skeleton = root.overrides;
    usize layerCount = 0;
    for (usize index = 0; index < set.added.Size(); ++index) {
        const PrefabAddedNode& node = set.added[index];
        if (node.kind != PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        if (layerCount >= nested.Size()) {
            return contract("there are more nested instance added nodes than nested archetypes");
        }

        const Archetype& layer = nested[layerCount];
        if (layer.Get() == nullptr || layer->Configuration() != configuration ||
            !layer->LayeredNested().IsEmpty() || !(layer->Asset() == node.prefab.asset)) {
            return contract("a nested archetype is missing, layered, of another configuration, "
                            "or another prefab");
        }

        // 층 경로는 [G] + G 안 경로다(걷기 깊이 검사와 같은 한도 — 캐시 원형 항목은 걷지 않는다).
        if (1 + layer->MaxNestingHeight() > MaxPrefabNestingDepth) {
            Log::Error(LogPrefabExpand,
                       "Prefab {Prefab} added nested prefab {Nested} would nest deeper than "
                       "{Limit} levels",
                       baseAsset.value, layer->Asset().value, MaxPrefabNestingDepth);
            return ExpandFail<Archetype>(failure, ErrorCode::CapacityExceeded, baseAsset,
                                         AssetDiagnosticCode::PrefabDepthExceeded);
        }

        PrefabNodeAddress address(allocator);
        address.node = set.addresses[set.archetypeNodes + index].node;
        PrefabAddedNode copy(allocator);
        copy.kind = PrefabAddedNodeKind::NestedInstance;
        copy.transform = node.transform;
        if (!copy.prefab.TryAssign(node.prefab) || !skeleton.addresses.TryPushBack(Move(address)) ||
            !skeleton.added.TryPushBack(Move(copy)) ||
            !root.layered.TryPushBack(
                PrefabLayeredNested{set.addresses[set.archetypeNodes + index].node,
                                    node.prefab.asset, node.transform, layer})) {
            return ExpandFail<Archetype>(failure, ErrorCode::OutOfMemory, baseAsset);
        }

        ++layerCount;
    }

    if (layerCount == 0 || layerCount != nested.Size()) {
        return contract("the nested archetypes do not match the nested instance added nodes");
    }

    // lease는 원형이 쥔다(뿌리 입력을 거쳐 펼치기가 원형으로 옮긴다 — 호출자 배열은 빈다).
    if (leases != nullptr) {
        root.leases = Move(*leases);
        leases->Clear();
    }

    // 항목: 가상 뿌리(색인 열쇠만 — 기준과 겹치지 않는 파생 id), 기준, 층 원형(같은 AssetId는
    // 하나 — 같은 원형이어야 한다).
    PrefabResolveInput input(allocator);
    input.names = names;
    const GuidByteArray bytes = GuidBytes(baseAsset.value);
    const Span<const uint8> parts[] = {bytes.View()};
    input.root = AssetId{DeriveGuid(PrefabLayeredDomain, Span<const Span<const uint8>>(parts, 1))};
    input.rootKey = base->ResolvedRevision();
    const AssetId virtualRoot = input.root;
    auto addCached = [&](const Archetype& archetype) noexcept -> Result<void> {
        for (const PrefabResolveEntry& entry : input.entries) {
            if (entry.asset == archetype->Asset()) {
                if (!(entry.key == archetype->ResolvedRevision())) {
                    Log::Error(LogPrefabExpand,
                               "Prefab {Prefab} layered archetype input is malformed: two "
                               "archetypes of prefab {Other} differ",
                               baseAsset.value, archetype->Asset().value);
                    return ExpandFail<void>(failure, ErrorCode::InvalidArgument, baseAsset);
                }

                return Result<void>::Success();
            }
        }

        PrefabResolveEntry entry;
        entry.asset = archetype->Asset();
        entry.key = archetype->ResolvedRevision();
        entry.archetype = archetype;
        if (!input.entries.TryPushBack(Move(entry))) {
            return ExpandFail<void>(failure, ErrorCode::OutOfMemory, baseAsset);
        }

        return Result<void>::Success();
    };
    {
        PrefabResolveEntry entry;
        entry.asset = input.root;
        entry.key = input.rootKey;
        entry.input = Move(rootInput.Value());
        if (!input.entries.TryPushBack(Move(entry))) {
            return ExpandFail<Archetype>(failure, ErrorCode::OutOfMemory, baseAsset);
        }
    }

    if (auto added = addCached(base); !added) {
        return Out::Failure(added.Error());
    }

    for (const Archetype& layer : nested) {
        if (auto added = addCached(layer); !added) {
            return Out::Failure(added.Error());
        }
    }

    PrefabResolveOutput resolved(allocator);
    if (auto made = ResolvePrefabResolveInput(allocator, types, configuration, Move(input),
                                              resolved, failure);
        !made) {
        // 가상 뿌리 id는 어느 패키지에도 없다 — 진단을 기준 에셋으로 돌린다(15.29.16 R3).
        if (failure != nullptr && failure->asset == virtualRoot) {
            failure->asset = baseAsset;
        }

        Log::Error(
            LogPrefabExpand,
            "Prefab {Prefab} layered archetype with {Count} added nested prefabs could not "
            "be made ({Code})",
            baseAsset.value, layerCount,
            AssetDiagnosticName(failure != nullptr ? failure->code : AssetDiagnosticCode::None));
        return Out::Failure(made.Error());
    }

    return Out::Success(Move(resolved.root));
}

Result<SharedPtr<const PrefabArchetype>>
ExpandPrefabOverrideSet(Allocator& allocator, TypeRegistry& types, NamePool* names,
                        const SharedPtr<const PrefabArchetype>& base, const PrefabOverrideSet& set,
                        Span<const SharedPtr<const PrefabArchetype>> nested,
                        AssetDiagnostic* failure) noexcept {
    using Archetype = SharedPtr<const PrefabArchetype>;
    using Out = Result<Archetype>;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    const AssetId baseAsset = base.Get() != nullptr ? base->Asset() : AssetId{};
    if (base.Get() == nullptr || names == nullptr || !base->LayeredNested().IsEmpty()) {
        Log::Error(LogPrefabExpand,
                   "Prefab {Prefab} override set expansion input is malformed: the base archetype "
                   "or the name pool is missing, or the base is layered",
                   baseAsset.value);
        return ExpandFail<Archetype>(failure, ErrorCode::InvalidArgument, baseAsset);
    }

    // NestedInstance 추가 노드마다 nested[i]가 그 prefab의 같은 구성 평범한 원형이다(16.37.3절 B9
    // 5 — variant 게임 펼침처럼 G를 캐시 원형 항목으로 넣는다).
    auto contract = [&](const char* what) noexcept {
        Log::Error(LogPrefabExpand,
                   "Prefab {Prefab} override set expansion input is malformed: {What}",
                   baseAsset.value, StringView(what));
        return ExpandFail<Archetype>(failure, ErrorCode::InvalidArgument, baseAsset);
    };
    usize layerCount = 0;
    for (const PrefabAddedNode& node : set.added) {
        if (node.kind != PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        if (layerCount >= nested.Size()) {
            return contract("there are more nested instance added nodes than nested archetypes");
        }

        const Archetype& layer = nested[layerCount++];
        if (layer.Get() == nullptr || layer->Configuration() != base->Configuration() ||
            !layer->LayeredNested().IsEmpty() || !(layer->Asset() == node.prefab.asset)) {
            return contract("a nested archetype is missing, layered, of another configuration, "
                            "or another prefab");
        }
    }

    if (layerCount != nested.Size()) {
        return contract("the nested archetypes do not match the nested instance added nodes");
    }

    // 뿌리 입력: 기준 표지(asset·키)를 지니고 set 전부를 담는 가상 variant다.
    auto rootInput = UniquePtr<PrefabArchetypeInput>::TryMake(allocator, allocator);
    if (!rootInput) {
        return ExpandFail<Archetype>(failure, ErrorCode::OutOfMemory, baseAsset);
    }

    PrefabArchetypeInput& root = *rootInput.Value();
    root.asset = baseAsset;
    root.resolvedRevision = base->ResolvedRevision();
    root.base = baseAsset;
    if (auto copied = CopyPrefabOverrideSet(set, root.overrides); !copied) {
        return ExpandFail<Archetype>(failure, copied.Error(), baseAsset);
    }

    // 항목: 가상 뿌리(색인 열쇠만 — 기준과 겹치지 않는 파생 id)와 캐시 원형 기준이다.
    PrefabResolveInput input(allocator);
    input.names = names;
    const GuidByteArray bytes = GuidBytes(baseAsset.value);
    const Span<const uint8> parts[] = {bytes.View()};
    input.root =
        AssetId{DeriveGuid(PrefabExpandSetDomain, Span<const Span<const uint8>>(parts, 1))};
    input.rootKey = base->ResolvedRevision();
    const AssetId virtualRoot = input.root;
    {
        PrefabResolveEntry entry;
        entry.asset = input.root;
        entry.key = input.rootKey;
        entry.input = Move(rootInput.Value());
        if (!input.entries.TryPushBack(Move(entry))) {
            return ExpandFail<Archetype>(failure, ErrorCode::OutOfMemory, baseAsset);
        }
    }

    // 캐시 원형 항목(기준·G — 같은 AssetId는 하나, 같은 원형이어야 한다).
    auto addCached = [&](const Archetype& archetype) noexcept -> Result<void> {
        for (const PrefabResolveEntry& entry : input.entries) {
            if (entry.asset == archetype->Asset()) {
                if (!(entry.key == archetype->ResolvedRevision())) {
                    Log::Error(LogPrefabExpand,
                               "Prefab {Prefab} override set expansion input is malformed: two "
                               "archetypes of prefab {Other} differ",
                               baseAsset.value, archetype->Asset().value);
                    return ExpandFail<void>(failure, ErrorCode::InvalidArgument, baseAsset);
                }

                return Result<void>::Success();
            }
        }

        PrefabResolveEntry entry;
        entry.asset = archetype->Asset();
        entry.key = archetype->ResolvedRevision();
        entry.archetype = archetype;
        if (!input.entries.TryPushBack(Move(entry))) {
            return ExpandFail<void>(failure, ErrorCode::OutOfMemory, baseAsset);
        }

        return Result<void>::Success();
    };
    if (auto added = addCached(base); !added) {
        return Out::Failure(added.Error());
    }

    for (const Archetype& layer : nested) {
        if (auto added = addCached(layer); !added) {
            return Out::Failure(added.Error());
        }
    }

    PrefabResolveOutput resolved(allocator);
    if (auto made = ResolvePrefabResolveInput(allocator, types, base->Configuration(), Move(input),
                                              resolved, failure);
        !made) {
        // 가상 뿌리 id는 어느 패키지에도 없다 — 진단을 기준 에셋으로 돌린다.
        if (failure != nullptr && failure->asset == virtualRoot) {
            failure->asset = baseAsset;
        }

        Log::Error(
            LogPrefabExpand,
            "Prefab {Prefab} could not be expanded with an override set of {Count} entries: "
            "{Error} ({Code})",
            baseAsset.value, set.values.Size() + set.keys.Size() + set.added.Size(),
            ErrorCodeName(made.Error()),
            AssetDiagnosticName(failure != nullptr ? failure->code : AssetDiagnosticCode::None));
        return Out::Failure(made.Error());
    }

    return Out::Success(Move(resolved.root));
}

namespace {

const PrefabArchetype* FindRefreshSource(void* user, AssetId) noexcept {
    return static_cast<const SharedPtr<const PrefabArchetype>*>(user)->Get();
}

} // namespace

Result<SharedPtr<const PrefabArchetype>>
RefreshVanishedPrefabArchetype(Allocator& allocator, TypeRegistry& types, NamePool* names,
                               const SharedPtr<const PrefabArchetype>& source,
                               const SharedPtr<const PrefabArchetype>& layeredBase,
                               Span<const PrefabLayeredNested> layered,
                               AssetDiagnostic* failure) noexcept {
    using Archetype = SharedPtr<const PrefabArchetype>;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (source.Get() == nullptr || source->Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabExpand, "A prefab archetype can only drop removed class subobjects "
                                    "when it was resolved for the editor");
        return ExpandFail<Archetype>(failure, ErrorCode::InvalidArgument, AssetId{});
    }

    // 기준이 source이고 집합이 빈 펼치기다. 펼친 결과는 사라진 것만 빼면 source와 같다.
    PrefabArchetypeInput input(allocator);
    input.asset = source->Asset();
    input.base = source->Asset();
    input.resolvedRevision = source->ResolvedRevision();
    input.layeredBase = layeredBase;
    if (!input.layered.TryAppend(layered)) {
        return ExpandFail<Archetype>(failure, ErrorCode::OutOfMemory, source->Asset());
    }

    Archetype held = source;
    PrefabExpander expander(allocator, types, source->Configuration(), names, input,
                            &FindRefreshSource, &held, failure);
    return expander.Refresh(source);
}

bool MatchPrefabLayeredNested(Span<const PrefabLayeredNested> layered, const PrefabOverrideSet& set,
                              StringView* reason) noexcept {
    auto differ = [&](StringView what) noexcept {
        if (reason != nullptr) {
            *reason = what;
        }

        return false;
    };
    if (set.addresses.Size() < static_cast<usize>(set.archetypeNodes) + set.added.Size()) {
        return differ("the overrides' address table is shorter than its added nodes");
    }

    usize next = 0;
    for (usize index = 0; index < set.added.Size(); ++index) {
        const PrefabAddedNode& node = set.added[index];
        if (node.kind != PrefabAddedNodeKind::NestedInstance) {
            continue;
        }

        if (next >= layered.Size()) {
            return differ("the overrides add more nested instances");
        }

        // 층 표는 집합 값을 그대로 복사했으므로 transform 성분이 정확히 같아야 한다.
        const PrefabLayeredNested& expected = layered[next++];
        const Transform& transform = node.transform;
        if (!(set.addresses[set.archetypeNodes + index].node == expected.node)) {
            return differ("a nested instance node id differs");
        }

        if (!(node.prefab.asset == expected.prefab)) {
            return differ("a nested instance prefab differs");
        }

        if (!(transform.rotation == expected.transform.rotation) ||
            !(transform.translation == expected.transform.translation) ||
            !(transform.scale == expected.transform.scale)) {
            return differ("a nested instance transform differs");
        }
    }

    if (next != layered.Size()) {
        return differ("the overrides add fewer nested instances");
    }

    return true;
}

} // namespace rocks
