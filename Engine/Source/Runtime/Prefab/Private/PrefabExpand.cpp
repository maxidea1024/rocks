#include "PrefabArchetypeFinish.h"
#include "PrefabBodyNodes.h"
#include "PrefabOverrideApply.h"
#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ConstructionContext.h>
#include <Object/PathTarget.h>
#include <Object/PreparedReferences.h>
#include <Object/PropertyPath.h>
#include <Platform/Atomics.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabResolve.h>
#include <Prefab/PrefabSpawn.h>
#include <World/EntityRemap.h>
#include <WorldBody/WorldBody.h>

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
        : prefix(allocator), prefixTransforms(allocator), paths(allocator) {
    }

    const PrefabArchetype* archetype = nullptr;
    uint32 bundle = ExpandNoBundle;
    // 추가 중첩 층의 G(그 NestedInstance 추가 노드 NodeGuid)다. 본문 층·주 층은 빈 Guid다.
    Guid attach;
    // 층 접두 경로(바깥부터)와 원소마다 그 중첩 노드 transform이다.
    Array<Guid> prefix;
    Array<Transform> prefixTransforms;
    // 층 원형 경로 번호 → 펼친 경로 번호다.
    Array<uint32> paths;
    UniquePtr<WorldBodyStage> stage;
    Span<const ObjectHandle> staged;
};

// 집합 하나의 층 묶음이다(15.16절 — 주 층 뒤에 추가 중첩 층들).
struct ExpandBundle {
    explicit ExpandBundle(Allocator& allocator) noexcept
        : nodeInfo(allocator), stagedNodes(allocator), issues(allocator), issueNodes(allocator) {
    }

    const PrefabOverrideSet* set = nullptr;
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

Result<Guid> ExpandIssueUnderAttach(void* user, Guid old) noexcept {
    const auto& remap = *static_cast<const ExpandBundleRemap*>(user);
    return Result<Guid>::Success(DerivePrefabEntityId(remap.bundle->attach, old));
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

// 참조 행 자리 종류다(15.24절).
enum class ExpandRowSlot : uint8 {
    // 쓰지 않는다(대상 없음·진단).
    Skip,
    // 강한 단일 자리(최상위·struct 멤버·struct 배열 원소의 멤버) — staged PathWrite.
    Strong,
    // ObjectRefArray 원소 — 준비 사본을 거친 staged 쓰기.
    StrongElement,
    // weak 자리(단일·배열 원소) — Commit 뒤 PathRestoreWeakReference.
    Weak,
    // 위 셋이 아닌 끝·중간(타입 진단).
    Mismatch
};

// 행 경로를 경로 단계로 옮긴다(입력 계약이 단계 수 1..MaxPropertyPathSteps를 보장한다).
PropertyPath ExpandRowPath(const PrefabCrossReference& row,
                           PathStep (&steps)[MaxPropertyPathSteps]) noexcept {
    for (usize index = 0; index < row.path.Size(); ++index) {
        const LevelExpandedReferenceStep& saved = row.path[index];
        steps[index].fieldId = saved.field;
        steps[index].index = saved.indexed ? saved.index : 0;
        steps[index].selector = saved.indexed ? PathSelector::Index : PathSelector::None;
    }

    return PropertyPath{Span<const PathStep>(steps, row.path.Size())};
}

// 풀린 필드 사슬로 행 자리를 가른다: 중간 단계는 struct 필드(index 없음)나 원소가 struct인 Array의
// 원소(index 있음)만 되고, 끝은 강한 단일·ObjectRefArray 원소·weak(단일·Array 원소)다.
ExpandRowSlot ExpandClassifyRow(const PathFieldChain& chain,
                                const PrefabCrossReference& row) noexcept {
    const usize count = chain.count;
    if (count == 0 || count != row.path.Size()) {
        return ExpandRowSlot::Mismatch;
    }

    for (usize index = 0; index + 1 < count; ++index) {
        const FieldSchema& field = *chain.fields[index];
        const bool indexed = row.path[index].indexed;
        const bool member = field.value.kind == ValueKind::Struct && !indexed;
        const bool element = field.value.kind == ValueKind::Array &&
                             field.element.kind == ValueKind::Struct && indexed;
        if (!member && !element) {
            return ExpandRowSlot::Mismatch;
        }
    }

    const FieldSchema& last = *chain.fields[count - 1];
    const bool indexed = row.path[count - 1].indexed;
    const bool array = last.value.kind == ValueKind::Array;
    if (!indexed && last.value.kind == ValueKind::ObjectReference) {
        return ExpandRowSlot::Strong;
    }

    if (indexed && array && last.element.kind == ValueKind::ObjectReference) {
        return ExpandRowSlot::StrongElement;
    }

    if ((!indexed && last.value.kind == ValueKind::WeakObjectReference) ||
        (indexed && array && last.element.kind == ValueKind::WeakObjectReference)) {
        return ExpandRowSlot::Weak;
    }

    return ExpandRowSlot::Mismatch;
}

// ResolvePathFields NotFound의 갈래다(15.25절).
enum class ExpandMissingStep : uint8 {
    // 에디터 데이터를 뺀 빌드의 EditorOnly 필드다(행을 진단 없이 건너뛴다).
    EditorOnly,
    // 스키마에 없는 필드다(클래스가 바뀜 — 고아).
    Unknown,
    // 앞 단계가 struct가 아니다(비어 있는 InstancedStruct 등 — 타입 진단).
    Shape
};

// referrer 클래스 스키마를 최상위 → struct 멤버·struct 원소 순서로 따라가 없는 단계를 가른다.
ExpandMissingStep ExpandFindMissingStep(const TypeLease& lease,
                                        const PrefabCrossReference& row) noexcept {
    StructView view{};
    for (usize step = 0; step < row.path.Size(); ++step) {
        const bool top = step == 0;
        const TypeSchema& owner = top ? lease.Schema() : view.Schema();
        const Guid id = row.path[step].field;
        const usize index = top ? lease.FieldIndex(id) : view.FieldIndex(id);
        if (index == TypeLease::NoField) {
            return IsEditorOnlyFieldId(owner, id) ? ExpandMissingStep::EditorOnly
                                                  : ExpandMissingStep::Unknown;
        }

        if (step + 1 == row.path.Size()) {
            break;
        }

        view = top ? lease.FieldStruct(index) : view.FieldStruct(index);
        if (view.IsEmpty()) {
            return ExpandMissingStep::Shape;
        }
    }

    return ExpandMissingStep::Shape;
}

// 두 행이 같은 referrer의 같은 컨테이너 원소인지다(마지막 단계 index만 다르다).
bool ExpandSameContainer(const PrefabCrossReference& left,
                         const PrefabCrossReference& right) noexcept {
    if (left.referrer != right.referrer || left.path.Size() != right.path.Size()) {
        return false;
    }

    const usize last = left.path.Size() - 1;
    for (usize index = 0; index < last; ++index) {
        const LevelExpandedReferenceStep& a = left.path[index];
        const LevelExpandedReferenceStep& b = right.path[index];
        if (!(a.field == b.field) || a.indexed != b.indexed || a.index != b.index) {
            return false;
        }
    }

    return left.path[last].field == right.path[last].field &&
           left.path[last].indexed == right.path[last].indexed;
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
          info_(allocator), nodePaths_(allocator), entities_(allocator), roots_(allocator),
          finalCleared_(allocator), rowSlots_(allocator), rowTargets_(allocator),
          rowIssues_(allocator), issues_(allocator) {
    }

    Result<SharedPtr<const PrefabArchetype>> Run() noexcept;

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
    Result<void> AddBundle(const PrefabOverrideSet& set, AssetId prefab, Guid attach,
                           const Transform* transform) noexcept;
    Result<void> BuildPaths() noexcept;
    Result<void> CheckNodeLimit() const noexcept;
    Result<void> BuildPlans() noexcept;
    // 임시 Registry 안의 단계 전부다(Stage → 적용 → 다시 매기기 → 끝 검사 → Commit → 인코딩).
    Result<void> Expand(ObjectRegistry& registry, const ObjectAccessContext& access,
                        Array<RootRef<Object>>& held, PrefabBodyEncodeResult& encoded) noexcept;
    Result<void> StageLayers(ObjectRegistry& registry, const ObjectAccessContext& access,
                             ConstructionContext& transaction) noexcept;
    Result<void> CheckFrameCollision(ConstructionContext& transaction) noexcept;
    Result<bool> TargetMayHoldSoftEntityIds(ConstructionContext& transaction,
                                            const ExpandBundle& bundle,
                                            uint32 address) const noexcept;
    Result<void> ApplyBundles(ObjectRegistry& registry, const ObjectAccessContext& access,
                              ConstructionContext& transaction) noexcept;
    Result<void> RemapAddedLayers(ConstructionContext& transaction) noexcept;
    Result<void> RemapBundles(ConstructionContext& transaction) noexcept;
    Result<void> CollectOutput() noexcept;
    Result<void> CollectBundleOutput(const ExpandBundle& bundle) noexcept;
    Result<void> PushOutput(ObjectHandle handle, const PrefabNodeInfo& info, uint32 path) noexcept;
    Result<void> RunFinalCheck(ConstructionContext& transaction) noexcept;
    // 참조 행(15.24절): 입력 계약, 분류와 강한 자리 쓰기(Commit 전), weak 자리 쓰기(Commit 뒤).
    Result<void> CheckCrossReferences() const noexcept;
    Result<void> WriteCrossReferences(ObjectRegistry& registry, const ObjectAccessContext& access,
                                      ConstructionContext& transaction) noexcept;
    Result<void> WriteRowElements(ObjectRegistry& registry, const ObjectAccessContext& access,
                                  ConstructionContext& transaction, usize first,
                                  usize end) noexcept;
    Result<void> RestoreWeakCrossReferences(ObjectRegistry& registry,
                                            const ObjectAccessContext& access) noexcept;
    Result<void> AddRowIssue(AssetDiagnosticCode code, usize row) noexcept;
    Result<void> RowFailed(usize row, ErrorCode error, PropertyPathError reason) noexcept;
    Result<void> ClassifyRow(ConstructionContext& transaction, ObjectRegistry& registry,
                             const ObjectAccessContext& access, usize row,
                             ExpandRowSlot& slot) noexcept;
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
    Array<ObjectHandle> roots_;
    // 끝 검사가 값을 지운 펼친 노드 표지다(nodes_ 길이).
    Array<uint8> finalCleared_;
    // 참조 행마다 자리 종류와 대상 handle, 행 진단이다(input_.crossReferences 길이).
    Array<ExpandRowSlot> rowSlots_;
    Array<ObjectHandle> rowTargets_;
    Array<PrefabArchetypeIssue> rowIssues_;
    Array<PrefabArchetypeIssue> issues_;
    bool layerChangedDefaults_ = false;
};

Result<void> PrefabExpander::Contract(const char* what) const noexcept {
    Log::Error(LogPrefabExpand, "Prefab {Prefab} expansion input is malformed: {What}",
               Asset().value, what);
    return Fail(ErrorCode::InvalidArgument);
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

    if (auto built = BuildPlans(); !built) {
        return Result<Out>::Failure(built.Error());
    }

    // plan 뒤에 센다(추가 Object의 선언 subobject 수는 plan의 타입 lease가 안다 — 15.21절).
    if (auto checked = CheckNodeLimit(); !checked) {
        return Result<Out>::Failure(checked.Error());
    }

    PrefabBodyEncodeResult encoded(allocator_);
    Result<void> expanded = Result<void>::Success();
    {
        RegistryOptions options;
        options.names = names_;
        const uint64 sequence = platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
            &NextPrefabExpandContext, uint64{1});
        ObjectRegistry registry(allocator_, types_,
                                ContextId{PrefabExpandContextHigh, sequence + 1}, options);
        const ObjectAccessContext access = registry.OwnerAccess();
        Array<RootRef<Object>> held(allocator_);
        expanded = Expand(registry, access, held, encoded);
        // Registry를 닫기 전에 그것을 가리키는 것을 모두 놓는다(쥔 root·적용 문맥·Stage).
        for (RootRef<Object>& root : held) {
            root.Reset();
        }

        for (ExpandBundle& bundle : bundles_) {
            bundle.apply = UniquePtr<prefab_override_apply::OverrideApply>();
        }

        for (ExpandLayer& layer : layers_) {
            layer.stage = UniquePtr<WorldBodyStage>();
            layer.staged = {};
        }

        if (auto closed = registry.Shutdown(access); !closed) {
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

    // 다시 인코딩한 표의 판정(15.17절 — 지금 기본값으로 인코딩했으므로 기본값 변경은 없다)과
    // NodeTable이다.
    PrefabArchetypeParts parts(allocator_);
    {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyTableOptions options;
        options.configuration = configuration_;
        options.label = "Prefab body";
        options.diagnostic = &code;
        const WorldBodyTables tables{encoded.description.types.View(),
                                     encoded.description.subobjects.View()};
        if (auto judged = CheckWorldBodyTables(allocator_, types_, tables, options, parts.judged);
            !judged) {
            return ExpandFail<Out>(failure_, judged.Error(), Asset(), code);
        }
    }

    Array<GraphNodeTableEntry> table(allocator_);
    if (auto read =
            ReadGraphNodeTable(allocator_, encoded.bytes.View(), MakePrefabGraphLimits(), table);
        !read) {
        return ExpandFail<Out>(failure_, read.Error(), Asset());
    }

    if (auto collected = CollectIssues(); !collected) {
        return Result<Out>::Failure(collected.Error());
    }

    parts.asset = input_.asset;
    parts.resolvedRevision = input_.resolvedRevision;
    parts.configuration = configuration_;
    parts.body = Move(encoded.bytes);
    parts.nodeInfo = Move(info_);
    parts.bodyTypes = Move(encoded.description.types);
    parts.bodySubobjects = Move(encoded.description.subobjects);
    parts.nodePaths = Move(nodePaths_);
    parts.paths = Move(paths_);
    parts.issues = Move(issues_);
    parts.layerChangedDefaults = layerChangedDefaults_;
    return FinishPrefabArchetype(allocator_, types_, Move(parts), table.View(), failure_);
}

Result<void> PrefabExpander::AddBundle(const PrefabOverrideSet& set, AssetId prefab, Guid attach,
                                       const Transform* transform) noexcept {
    const PrefabArchetype* archetype = lookup_(lookupUser_, prefab);
    if (archetype == nullptr) {
        return Contract("a base or nested prefab has no resolved archetype");
    }

    ExpandLayer layer(allocator_);
    layer.archetype = archetype;
    layer.bundle = static_cast<uint32>(bundles_.Size());
    if (transform != nullptr &&
        (!layer.prefix.TryPushBack(attach) || !layer.prefixTransforms.TryPushBack(*transform))) {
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
        return AddBundle(input_.overrides, input_.base, Guid{}, nullptr);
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
                                   &nested.transform);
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

            PrefabArchetypePath full(allocator_);
            if (!full.path.TryAppend(layer.prefix.View()) ||
                !full.path.TryAppend(row.path.View()) ||
                !full.transforms.TryAppend(layer.prefixTransforms.View()) ||
                !full.transforms.TryAppend(row.transforms.View()) ||
                !paths_.TryPushBack(Move(full))) {
                return Fail(ErrorCode::OutOfMemory);
            }

            (void)layer.paths.TryPushBack(static_cast<uint32>(paths_.Size() - 1));
        }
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

    if (total > MaxPrefabNodes) {
        Log::Error(LogPrefabExpand,
                   "Prefab {Prefab} expands to {Count} nodes, more than the prefab node limit "
                   "{Limit}",
                   Asset().value, total, MaxPrefabNodes);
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
                                    PrefabBodyEncodeResult& encoded) noexcept {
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
            if (auto bound = FinishWorldBodyCommit(*layer.stage); !bound) {
                return Fail(bound.Error());
            }
        }
    }

    // staged weak 대상은 게시된 객체만 되므로 weak 행은 Commit 뒤에 쓴다(15.24절).
    if (auto restored = RestoreWeakCrossReferences(registry, access); !restored) {
        return restored;
    }

    if (auto checked = CheckNodeSet(registry, access, held.View()); !checked) {
        return checked;
    }

    if (auto made =
            EncodePrefabNodes(allocator_, registry, types_, access, configuration_, nodes_.View(),
                              info_.View(), entities_.View(), encoded, failure_);
        !made) {
        return ExpandForward<void>(failure_, made.Error(), Asset());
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
        load.judged = &layer.archetype->Judged();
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
        const WorldBodyTables tables{archetype.BodyTypes(), archetype.BodySubobjects()};
        auto stage =
            BeginWorldBody(allocator_, registry, types_, access, archetype.Body(), tables, load);
        if (!stage) {
            return Fail(stage.Error(), code);
        }

        if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            return Fail(valid.Error(), code);
        }

        auto staged = StageWorldBodyObjects(*stage.Value(), transaction);
        if (!staged) {
            return Fail(staged.Error(), code);
        }

        layer.staged = staged.Value();
        layer.stage = Move(stage.Value());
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
                DerivePrefabAddressEntity(layer.prefix.View(), archetype.NodeEntity(node));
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
            if (auto reported = bundle.apply->ReportBodyReferences(
                    *layers_[bundle.firstLayer + layer].stage, layer);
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
                                        uint32 path) noexcept {
    if (!nodes_.TryPushBack(handle) || !info_.TryPushBack(info) || !nodePaths_.TryPushBack(path) ||
        !entities_.TryPushBack(DerivePrefabAddressEntity(paths_[path].path.View(), info.node))) {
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
            if (auto pushed = PushOutput(layer.staged[node], archetype.NodeInfo()[node],
                                         layer.paths[archetype.NodePaths()[node]]);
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
                                         member.paths[archetype.NodePaths()[node]]);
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
        if (auto pushed = PushOutput(handle, info, mainPath); !pushed) {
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
            if (auto pushed = PushOutput(declared[slot], inner, mainPath); !pushed) {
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

Result<void> PrefabExpander::AddRowIssue(AssetDiagnosticCode code, usize row) noexcept {
    const uint32 referrer = input_.crossReferences[row].referrer;
    PrefabArchetypeIssue entry;
    entry.layer = PrefabArchetypeLayer{Asset(), nodePaths_[referrer]};
    entry.issue.code = code;
    entry.issue.kind = PrefabOverrideEntryKind::CrossReference;
    entry.issue.entry = static_cast<uint32>(row);
    entry.issue.node = info_[referrer].node;
    if (!rowIssues_.TryPushBack(entry)) {
        return Fail(ErrorCode::OutOfMemory);
    }

    // Cooked는 고아·타입 진단을 실패로 바꾼다(override 항목과 같은 13.6.4절 규칙 — 지운 대상은
    // 진단만).
    const bool rejected = code == AssetDiagnosticCode::PrefabOverrideOrphaned ||
                          code == AssetDiagnosticCode::PrefabOverrideTypeMismatch;
    if (Cooked() && rejected) {
        Log::Error(LogPrefabExpand,
                   "Prefab {Prefab} reference row {Row} is orphaned or mismatched ({Code}); a "
                   "cooked expansion rejects it",
                   Asset().value, row, AssetDiagnosticName(code));
        return Fail(ErrorCode::InvalidArgument, code);
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::RowFailed(usize row, ErrorCode error,
                                       PropertyPathError reason) noexcept {
    // 쓰기의 TypeMismatch는 대상 타입이 자리 기대 타입과 다름이고(모양은 분류가 이미 봤다), 경로가
    // 닿을 수 없는 값·묶음 값은 참조가 아닌 자리다.
    const bool unreachable =
        error == ErrorCode::Unsupported &&
        (reason == PropertyPathError::NoPathAccess || reason == PropertyPathError::AggregateValue);
    if (error == ErrorCode::TypeMismatch || unreachable) {
        return AddRowIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, row);
    }

    if (error == ErrorCode::OutOfMemory) {
        return Fail(error);
    }

    if (error == ErrorCode::InvalidArgument && reason == PropertyPathError::IndexOutOfRange) {
        Log::Error(LogPrefabExpand,
                   "Prefab {Prefab} reference row {Row} does not fit its referrer's body (an "
                   "element index past the end)",
                   Asset().value, row);
        return Fail(ErrorCode::CorruptData);
    }

    Log::Error(LogPrefabExpand,
               "Prefab {Prefab} reference row {Row} could not be written: {Error} (path reason "
               "{Reason})",
               Asset().value, row, ErrorCodeName(error), static_cast<uint32>(reason));
    return Fail(error);
}

Result<void> PrefabExpander::ClassifyRow(ConstructionContext& transaction, ObjectRegistry& registry,
                                         const ObjectAccessContext& access, usize row,
                                         ExpandRowSlot& slot) noexcept {
    slot = ExpandRowSlot::Skip;
    const PrefabCrossReference& saved = input_.crossReferences[row];
    const ObjectHandle referrer = nodes_[saved.referrer];
    PathStep steps[MaxPropertyPathSteps];
    PathFieldChain chain;
    auto resolved = ResolvePathFields(registry, access, PathTarget::Staged(transaction, referrer),
                                      ExpandRowPath(saved, steps), chain);
    if (!resolved) {
        const ErrorCode error = resolved.Error();
        if (error == ErrorCode::TypeMismatch || error == ErrorCode::Unsupported) {
            return AddRowIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, row);
        }

        if (error != ErrorCode::NotFound) {
            return RowFailed(row, error, PropertyPathError::None);
        }

        auto lease = transaction.AcquireType(referrer);
        if (!lease) {
            return Fail(lease.Error());
        }

        switch (ExpandFindMissingStep(lease.Value(), saved)) {
        case ExpandMissingStep::EditorOnly:
            return Result<void>::Success();
        case ExpandMissingStep::Unknown:
            return AddRowIssue(AssetDiagnosticCode::PrefabOverrideOrphaned, row);
        case ExpandMissingStep::Shape:
            break;
        }

        return AddRowIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, row);
    }

    // 사슬 플래그(15.25절): Cooked의 EditorOnly는 진단 없이 건너뛰고, Transient(저장하지 않는
    // 자리)는 타입 진단이다.
    uint32 flags = 0;
    for (usize step = 0; step < chain.count; ++step) {
        flags |= chain.fields[step]->flags;
    }

    if (Cooked() && HasFlag(flags, FieldFlags::EditorOnly)) {
        return Result<void>::Success();
    }

    const ExpandRowSlot classified = ExpandClassifyRow(chain, saved);
    if (HasFlag(flags, FieldFlags::Transient) || classified == ExpandRowSlot::Mismatch) {
        return AddRowIssue(AssetDiagnosticCode::PrefabOverrideTypeMismatch, row);
    }

    slot = classified;
    return Result<void>::Success();
}

Result<void> PrefabExpander::WriteCrossReferences(ObjectRegistry& registry,
                                                  const ObjectAccessContext& access,
                                                  ConstructionContext& transaction) noexcept {
    const Span<const PrefabCrossReference> rows = input_.crossReferences.View();
    if (rows.IsEmpty()) {
        return Result<void>::Success();
    }

    if (!rowSlots_.TryResize(rows.Size()) || !rowTargets_.TryResize(rows.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    // 펼친 노드 표다(주소 Entity → 펼친 노드 번호 — 추가 노드·추가 중첩 층 노드도 담는다).
    HashMap<Guid, uint32> addressed(allocator_);
    if (!addressed.Reserve(entities_.Size())) {
        return Fail(ErrorCode::OutOfMemory);
    }

    for (usize node = 0; node < entities_.Size(); ++node) {
        if (addressed.Find(entities_[node]) != nullptr) {
            return Contract("two expanded nodes share an address entity");
        }

        if (!addressed.Insert(entities_[node], static_cast<uint32>(node))) {
            return Fail(ErrorCode::OutOfMemory);
        }
    }

    // 1. 대상 찾기와 분류.
    for (usize index = 0; index < rows.Size(); ++index) {
        const PrefabCrossReference& row = rows[index];
        rowSlots_[index] = ExpandRowSlot::Skip;
        const uint32* found = addressed.Find(
            DerivePrefabAddressEntity(row.target.instancePath.View(), row.target.node));
        if (found == nullptr) {
            if (auto added = AddRowIssue(AssetDiagnosticCode::PrefabReferenceToRemovedNode, index);
                !added) {
                return added;
            }

            continue;
        }

        if (auto classified = ClassifyRow(transaction, registry, access, index, rowSlots_[index]);
            !classified) {
            return classified;
        }

        rowTargets_[index] = nodes_[*found];
    }

    // 2. 강한 자리(staged 간선). 같은 컨테이너의 이웃 원소 행은 준비 사본 하나로 모은다.
    PathStep steps[MaxPropertyPathSteps];
    FieldValue value(allocator_);
    value.kind = ValueKind::ObjectReference;
    for (usize index = 0; index < rows.Size();) {
        if (rowSlots_[index] == ExpandRowSlot::Strong) {
            value.reference = rowTargets_[index];
            PropertyPathFailure reason;
            if (auto written = PathWrite(
                    registry, access, PathTarget::Staged(transaction, nodes_[rows[index].referrer]),
                    ExpandRowPath(rows[index], steps), value, nullptr, &reason);
                !written) {
                if (auto failed = RowFailed(index, written.Error(), reason.reason); !failed) {
                    return failed;
                }
            }

            ++index;
            continue;
        }

        if (rowSlots_[index] != ExpandRowSlot::StrongElement) {
            ++index;
            continue;
        }

        usize end = index + 1;
        while (end < rows.Size() && rowSlots_[end] == ExpandRowSlot::StrongElement &&
               ExpandSameContainer(rows[index], rows[end])) {
            ++end;
        }

        if (auto written = WriteRowElements(registry, access, transaction, index, end); !written) {
            return written;
        }

        index = end;
    }

    return Result<void>::Success();
}

Result<void> PrefabExpander::WriteRowElements(ObjectRegistry& registry,
                                              const ObjectAccessContext& access,
                                              ConstructionContext& transaction, usize first,
                                              usize end) noexcept {
    const Span<const PrefabCrossReference> rows = input_.crossReferences.View();
    PreparedReferences stage(allocator_);
    const PathTarget target =
        PathTarget::Staged(transaction, nodes_[rows[first].referrer]).WithReferences(stage);
    FieldValue value(allocator_);
    value.kind = ValueKind::ObjectReference;
    PathStep steps[MaxPropertyPathSteps];
    for (usize index = first; index < end; ++index) {
        value.reference = rowTargets_[index];
        PropertyPathFailure reason;
        if (auto written = PathWrite(registry, access, target, ExpandRowPath(rows[index], steps),
                                     value, nullptr, &reason);
            !written) {
            if (auto failed = RowFailed(index, written.Error(), reason.reason); !failed) {
                return failed;
            }
        }
    }

    // 모든 원소가 타입 진단이면 사본이 묶이지 않았다(바꿀 것이 없다).
    if (!stage.IsReady()) {
        return Result<void>::Success();
    }

    if (auto prepared = stage.PreparePublish(); !prepared) {
        return Fail(prepared.Error());
    }

    // 원소마다 검증을 마친 뒤의 게시 실패는 묶음 전체가 빠지므로 해석 실패다(15.25절).
    if (auto published = stage.Publish(); !published) {
        if (published.Error() != ErrorCode::OutOfMemory) {
            Log::Error(LogPrefabExpand,
                       "Prefab {Prefab} reference rows {First}..{Last} could not publish their "
                       "array: {Error}",
                       Asset().value, first, end - 1, ErrorCodeName(published.Error()));
        }

        return Fail(published.Error());
    }

    return Result<void>::Success();
}

Result<void>
PrefabExpander::RestoreWeakCrossReferences(ObjectRegistry& registry,
                                           const ObjectAccessContext& access) noexcept {
    const Span<const PrefabCrossReference> rows = input_.crossReferences.View();
    PathStep steps[MaxPropertyPathSteps];
    for (usize index = 0; index < rowSlots_.Size(); ++index) {
        if (rowSlots_[index] != ExpandRowSlot::Weak) {
            continue;
        }

        PropertyPathFailure reason;
        if (auto restored = PathRestoreWeakReference(registry, access, nodes_[rows[index].referrer],
                                                     ExpandRowPath(rows[index], steps),
                                                     rowTargets_[index], &reason);
            !restored) {
            if (auto failed = RowFailed(index, restored.Error(), reason.reason); !failed) {
                return failed;
            }
        }
    }

    return Result<void>::Success();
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

bool ExpandHasComposition(const PrefabArchetypeInput& input) noexcept {
    return !input.base.IsNull() || !input.nested.IsEmpty() || !input.crossReferences.IsEmpty() ||
           !IsEmptyPrefabOverrideSet(input.overrides);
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
            if (!ExpandHasComposition(*entry.input)) {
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

} // namespace rocks
