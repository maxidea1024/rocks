#include <Base/Compiler.h>
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <AssetRuntime/Package.generated.h>
#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <Base/NumericLimits.h>
#include <Core/Containers/HashMap.h>
#include <Core/Containers/HashSet.h>
#include <Core/Guid.h>
#include <Object/ConstructionContext.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabPlacement.h>
#include <Prefab/PrefabResolve.h>
#include <Prefab/PrefabSpawn.h>
#include <World/Actor.generated.h>
#include <World/EntityRemap.h>
#include <World/ScriptCreationScope.h>
#include <World/World.h>
#include <World/WorldCreationPermit.h>
#include <World/WorldSaveSource.h>
#include <WorldBody/WorldBody.h>

#include "PrefabOverrideApply.h"
#include "PrefabOverrideMigrate.h"
#include "PrefabPartialLinks.h"
#include "PrefabPartialSpawn.h"
#include "PrefabRowWrite.h"

// 프리팹 실행 중 생성이다(Docs/Design/Prefab/09-Pf3Spawn.ko.md 12.4·12.5절 PF3c). 한 묶음(인스턴스
// 여럿 — 일괄 spawn이 노드 합 한도로 나눈 단위)은 transaction 하나로 만들고 Commit 한 번에 공개한
// 뒤 인스턴스마다 편입한다(인스턴스가 Level·owner·부착 부모를 따로 가질 수 있다 — 편입 하나가
// 인스턴스의 원자 hook 구간 하나다).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabSpawn{"Prefab"};

template <class T>
Result<T> SpawnFail(AssetDiagnostic* failure, ErrorCode error, AssetId asset,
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
Result<T> SpawnForward(AssetDiagnostic* failure, ErrorCode error, AssetId asset) noexcept {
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

void ClearFailure(AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }
}

// 인스턴스 하나의 다시 매기기 문맥이다(RemapEntities user — 13.6.2·13.6.3절). apply가 있으면
// 만들지 않은 실효 노드(삭제·만들지 않은 추가 노드 — null)의 NodeGuid를 지우기 대응으로 더하고,
// 지운 값마다 본문 진단을 남긴다.
struct InstanceRemap {
    Guid instance;
    // 파생 틀이다(비면 [instance] — Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md 16.33.2절 O2).
    Span<const Guid> frame;
    // 구운 레벨 인스턴스 Guid다(비면 레벨 지역 값 그대로 — SpawnPrefabParams::levelInstanceGuid).
    Guid levelInstance;
    prefab_override_apply::OverrideApply* apply = nullptr;
    const PrefabArchetype* archetype = nullptr;
    Span<const ObjectHandle> nodes;
    // 일부만 만들면 그 계획이다. apply와 함께 있지 않다.
    const prefab_partial_spawn::PartialPlan* partial = nullptr;
    // 만든 루트가 유도한 값 대신 새 Entity ID를 받았으면 그 값이다. partial의 roots와 같은 차례다.
    Span<const Guid> ownIds;
};

// 경로 표에 항등이 아닌 transform이 있는지다(성분 비교 — 저장한 항등 값은 정확히 항등이다).
bool PrefabPathsHoldTransforms(const PrefabArchetype& archetype) noexcept {
    const Transform identity = Transform::Identity();
    for (const PrefabArchetypePath& row : archetype.Paths()) {
        for (const Transform& transform : row.transforms) {
            if (!(transform.rotation == identity.rotation) ||
                !(transform.translation == identity.translation) ||
                !(transform.scale == identity.scale)) {
                return true;
            }
        }
    }

    return false;
}

// 레벨 지역 Entity ID local을 레벨 인스턴스 levelInstance의 값으로 유도한다(비면 그대로 —
// World::AdoptLevel이 레벨 인스턴스 Actor에 쓰는 식과 같다).
Guid WrapLevelInstanceEntity(const Guid& levelInstance, const Guid& local) noexcept {
    return levelInstance == Guid{}
               ? local
               : DeriveGuid(World::LevelInstanceEntityDomain, levelInstance, local);
}

// RemapEntities의 새 값 콜백이다.
Result<Guid> IssueInstanceEntity(void* user, Guid old) noexcept {
    const auto& remap = *static_cast<const InstanceRemap*>(user);
    for (usize root = 0; root < remap.ownIds.Size(); ++root) {
        if (remap.partial->rootGuids[root] == old) {
            return Result<Guid>::Success(remap.ownIds[root]);
        }
    }

    return Result<Guid>::Success(WrapLevelInstanceEntity(
        remap.levelInstance, PrefabInstanceEntity(remap.instance, remap.frame, old)));
}

// 편집 놓기의 RemapEntities 새 값 콜백이다(값이 이미 원형 Entity라 그대로 둔다 — 지우기 대응만
// 쓴다).
Result<Guid> KeepPlacedEntity(void*, Guid old) noexcept {
    return Result<Guid>::Success(old);
}

// 만들지 않은 노드의 주소 Entity → 빈 Guid(그 SoftEntityId 값을 지운다)다. 원형 노드는 원형
// NodeEntity(펼친 원형의 중첩 노드는 경로로 감싼 값 — 15.16절), 추가 노드는 그 NodeGuid다.
Result<void> AddRemovedEntities(void* user, Array<EntityRemap>& out) noexcept {
    const auto& remap = *static_cast<const InstanceRemap*>(user);
    const usize archetypeCount = remap.archetype->NodeCount();
    for (usize node = 0; node < remap.nodes.Size(); ++node) {
        // 주 층 빈 경로 흡수 후보 추가 노드(Docs/Design/Prefab 16.28.7·16.29.8절)는 같은 Entity의
        // 원형 노드가 있다 — 지우지 않는다(흡수하지 못한 고아도 그 Entity는 원형 노드 몫이다).
        // 중첩 경로·층 후보는 원형 노드 Entity가 달라, 흡수해도 옛 값은 만들지 않은 노드처럼
        // 지운다(대상 유일 검사로 새 값에 대응할 수 없다). 그 후보는 늘 비Actor라 SoftEntityId가
        // 그 Entity를 담지 않는다(소유 Actor·이름 — 고칠 World 값이 없다, 19-Pf7c2Apply.ko.md
        // PF7c2c2). Actor가 안쪽 경로로 가는 경우는 PF7c3이 맡는다.
        if (node >= archetypeCount &&
            remap.apply->AbsorbKeepsEntity(static_cast<uint32>(node - archetypeCount))) {
            continue;
        }

        const Guid entity = node < archetypeCount
                                ? remap.archetype->NodeEntity(static_cast<uint32>(node))
                                : remap.apply->NodeGuid(node);
        if (remap.nodes[node].IsNull() && !out.TryPushBack(EntityRemap{entity, Guid{}})) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

// 일부만 만든 인스턴스가 만들지 않은 루트 Actor의 대응이다.
Result<void> AddUnspawnedEntities(void* user, Array<EntityRemap>& out) noexcept {
    const auto& remap = *static_cast<const InstanceRemap*>(user);
    return prefab_partial_spawn::AddMissingEntities(*remap.partial, &IssueInstanceEntity, user,
                                                    out);
}

// 일부만 만든 인스턴스의 links를 짓는다. 뒤에도 채우지 못할 자리가 있으면 한 번 경고한다(told는
// 알린 prefab이다).
Result<void> BuildPartialLinks(World& world, InstanceRemap remap, bool received,
                               const PrefabDroppedReferences& dropped, HashSet<Guid>& told,
                               prefab_partial_spawn::PartialLinks& links) noexcept {
    const PrefabArchetype& archetype = *remap.archetype;
    ObjectAccessScope scope(world.Access());
    auto built = links.Build(world, {.archetype = archetype,
                                     .plan = *remap.partial,
                                     .dropped = dropped,
                                     .nodes = remap.nodes,
                                     .issue = &IssueInstanceEntity,
                                     .user = &remap,
                                     .received = received});
    const Guid& prefab = archetype.Asset().value;
    if (built && links.Unlinked() + links.UnboundEvents() != 0 && !told.Contains(prefab)) {
        // 적을 메모리가 없으면 다음에도 알린다.
        (void)told.Add(prefab);
        Log::Warning(LogPrefabSpawn,
                     "Prefab {Prefab} is created one root actor at a time here, and {Count} "
                     "references and {Events} event bindings to its other root actors are lost. "
                     "Only weak references outside maps and sets are filled when those actors "
                     "arrive. Use a weak reference or replicate the field, and bind events in code",
                     prefab, links.Unlinked(), links.UnboundEvents());
    }

    return built;
}

// 지운 SoftEntityId 값 하나의 본문 진단이다(node = 값을 담은 노드 — 지운 값 수만큼만 훑는다).
Result<void> ReportClearedEntity(void* user, usize node, ObjectHandle, Guid) noexcept {
    const auto& remap = *static_cast<const InstanceRemap*>(user);
    return remap.apply->AddBodyIssue(node);
}

// record의 추가 Object 노드 G마다 그 클래스 선언 subobject id로 PrefabSubobjectNodeGuid(G, id)가
// node인 것을 찾는다(15.29.11절). 찾으면 known이고 handle은 G 아래 소유 필드 실효 이름(도구 이름,
// 없으면 C++ 이름 — 수집·graph와 같은 판정)의 자식이다(없으면 null). G가 만들어지지 않았거나 더
// 살아 있지 않으면(파괴 대기·회수 — 타입을 얻지 못함) 건너뛴다: 그 아래 노드는 지운 노드처럼
// 모르는 NodeGuid(NotFound)이고 다른 추가 노드 조회를 막지 않는다.
Result<ObjectHandle> FindAddedSubobject(World& world, const PrefabInstanceRecord& record,
                                        const Guid& node, bool& known) noexcept {
    ObjectRegistry& objects = world.Objects();
    for (usize index = 0; index < record.added.Size(); ++index) {
        const ObjectHandle owner = record.added[index].handle;
        if (owner.IsNull() || index >= record.overrides.added.Size() ||
            record.overrides.added[index].kind != PrefabAddedNodeKind::Object) {
            continue;
        }

        auto type = objects.AcquireType(world.Access(), owner);
        if (!type) {
            continue;
        }

        const TypeSchema& schema = type.Value().Schema();
        for (const SubobjectSchema& declared : schema.subobjects) {
            if (!(PrefabSubobjectNodeGuid(record.added[index].node, declared.id) == node)) {
                continue;
            }

            known = true;
            for (const FieldSchema& field : schema.fields) {
                if (!(field.id == declared.id)) {
                    continue;
                }

                const Span<const char> name = EffectiveToolName(field);
                auto child =
                    objects.FindChild(world.Access(), owner, StringView(name.Data(), name.Size()));
                if (!child) {
                    return child.Error() == ErrorCode::NotFound
                               ? Result<ObjectHandle>::Success(ObjectHandle{})
                               : Result<ObjectHandle>::Failure(child.Error());
                }

                return child;
            }

            return Result<ObjectHandle>::Success(ObjectHandle{});
        }
    }

    return Result<ObjectHandle>::Success(ObjectHandle{});
}

// 편집 열기 행 채우기 입력 계약이다(15.29.10절 — 행이 없으면 늘 성공).
Result<void> CheckPlaceRows(Span<const PrefabCrossReference> rows,
                            const PrefabPlaceReferences* references, usize nodeCount,
                            AssetId asset) noexcept {
    if (rows.IsEmpty()) {
        return Result<void>::Success();
    }

    if (references->resolve == nullptr) {
        Log::Error(LogPrefabSpawn, "Prefab {Prefab} open has reference rows but no target resolver",
                   asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize index = 0; index < rows.Size(); ++index) {
        const PrefabCrossReference& row = rows[index];
        if (row.referrer >= nodeCount || row.path.IsEmpty() ||
            row.path.Size() > MaxPropertyPathSteps) {
            Log::Error(LogPrefabSpawn,
                       "Prefab {Prefab} open reference row {Row} does not fit the body (referrer "
                       "{Referrer} of {Nodes} nodes, {Steps} path steps)",
                       asset.value, index, row.referrer, nodeCount, row.path.Size());
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

// 편집 열기 행 진단을 받는 곳이다(받을 곳이 없으면 끝날 때 종류·코드마다 Warning 로그).
struct PlaceRowIssues {
    PlaceRowIssues(Allocator& allocator, const PrefabPlaceReferences* references,
                   Span<const PrefabNodeInfo> nodeInfo, const PrefabOverrideSet* set,
                   AssetId asset) noexcept
        : references(references), nodeInfo(nodeInfo), set(set), asset(asset), local(allocator) {
    }

    PlaceRowIssues(const PlaceRowIssues&) = delete;
    PlaceRowIssues& operator=(const PlaceRowIssues&) = delete;

    ~PlaceRowIssues() {
        if (!local.IsEmpty()) {
            LogPrefabOverrideIssues(asset, local.View());
        }
    }

    static Result<void> Add(void* user, AssetDiagnosticCode code, usize row) noexcept {
        auto& self = *static_cast<PlaceRowIssues*>(user);
        PrefabOverrideIssue issue;
        issue.code = code;
        issue.kind = PrefabOverrideEntryKind::CrossReference;
        issue.entry = static_cast<uint32>(row);
        // referrer가 원형 노드 수 이상이면 집합 추가 노드다(CheckPlaceRows가 범위를 봤다).
        const uint32 referrer = self.references->rows[row].referrer;
        issue.node =
            referrer < self.nodeInfo.Size()
                ? self.nodeInfo[referrer].node
                : self.set->addresses[self.set->archetypeNodes + referrer - self.nodeInfo.Size()]
                      .node;
        Array<PrefabOverrideIssue>& out =
            self.references->issues != nullptr ? *self.references->issues : self.local;
        if (!out.TryPushBack(issue)) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    const PrefabPlaceReferences* references = nullptr;
    Span<const PrefabNodeInfo> nodeInfo;
    // 놓기 집합이다(추가 노드 referrer의 NodeGuid — 없으면 null).
    const PrefabOverrideSet* set = nullptr;
    AssetId asset{};
    Array<PrefabOverrideIssue> local;
};

// 편집 열기 행의 대상 찾기·분류·강한 자리 쓰기다(Stage 뒤·Commit 전 — nodes는 본문 staged 노드).
Result<void> WritePlaceRows(prefab_row_write::RowWriter& writer,
                            const PrefabPlaceReferences& references, World& world,
                            ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                            AssetId asset) noexcept {
    const Span<const PrefabCrossReference> rows = references.rows;
    if (auto prepared = writer.Prepare(rows); !prepared) {
        return prepared;
    }

    // 집합이 지운 노드·만들지 않은 추가 노드가 referrer인 행은 대상을 찾지 않고 건너뛴다(Prepare가
    // 모든 행을 Skip으로 잡는다 — 원인 진단은 삭제 선택·적용 부품의 고아 진단, 16.29.12절).
    usize skipped = 0;
    for (usize index = 0; index < rows.Size(); ++index) {
        if (nodes[rows[index].referrer].IsNull()) {
            ++skipped;
            continue;
        }

        auto target = references.resolve(rows[index].target, references.user);
        if (!target) {
            return Result<void>::Failure(target.Error());
        }

        if (auto classified = writer.Classify(transaction, world.Objects(), world.Access(), index,
                                              nodes[rows[index].referrer], target.Value());
            !classified) {
            return classified;
        }
    }

    if (skipped != 0) {
        Log::Debug(
            LogPrefabSpawn,
            "Prefab {Prefab} open skipped {Count} reference rows whose referrer the overrides "
            "removed",
            asset.value, skipped);
    }

    return writer.WriteStrong(world.Objects(), world.Access(), transaction);
}

} // namespace

void LogPrefabOverrideIssues(AssetId asset, Span<const PrefabOverrideIssue> issues) noexcept {
    // 종류·코드마다 한 줄(개수와 첫 노드)이다. 진단 수는 항목 수 이하라 두 겹 훑기로 충분하다.
    for (usize index = 0; index < issues.Size(); ++index) {
        const PrefabOverrideIssue& issue = issues[index];
        bool seen = false;
        for (usize earlier = 0; earlier < index && !seen; ++earlier) {
            seen = issues[earlier].code == issue.code && issues[earlier].kind == issue.kind;
        }

        if (seen) {
            continue;
        }

        usize count = 0;
        for (usize later = index; later < issues.Size(); ++later) {
            count += issues[later].code == issue.code && issues[later].kind == issue.kind ? 1 : 0;
        }

        Log::Warning(LogPrefabSpawn,
                     "Prefab {Prefab} override: {Count} entries of kind {Kind} reported {Code} "
                     "(first node {NodeHigh}:{NodeLow})",
                     asset.value, count, static_cast<uint32>(issue.kind),
                     AssetDiagnosticName(issue.code), issue.node.high, issue.node.low);
    }
}

Guid PrefabInstanceKey(const Guid& levelInstanceGuid, const Guid& instanceGuid) noexcept {
    return levelInstanceGuid == Guid{}
               ? instanceGuid
               : DeriveGuid(World::LevelInstanceEntityDomain, levelInstanceGuid, instanceGuid);
}

Guid DerivePrefabAddressEntity(Span<const Guid> path, const Guid& node) noexcept {
    Guid entity = node;
    for (usize index = path.Size(); index > 0; --index) {
        entity = DerivePrefabEntityId(path[index - 1], entity);
    }

    return entity;
}

Guid PrefabInstanceEntity(const Guid& instanceGuid, Span<const Guid> frame,
                          const Guid& entity) noexcept {
    return frame.IsEmpty() ? DerivePrefabEntityId(instanceGuid, entity)
                           : DerivePrefabAddressEntity(frame, entity);
}

bool IsCanonicalPrefabEntityFrame(const Guid& instanceGuid, Span<const Guid> frame) noexcept {
    if (frame.IsEmpty()) {
        return true;
    }

    if (frame.Size() > MaxPrefabEntityPathDepth ||
        (frame.Size() == 1 && frame[0] == instanceGuid)) {
        return false;
    }

    for (const Guid& element : frame) {
        if (element == Guid{}) {
            return false;
        }
    }

    return true;
}

Result<ComponentAnchorFrame> MakePrefabPathAnchorFrame(const PrefabArchetype& archetype,
                                                       uint32 path) noexcept {
    const Span<const PrefabArchetypePath> paths = archetype.Paths();
    if (path >= paths.Size()) {
        return Result<ComponentAnchorFrame>::Failure(ErrorCode::InvalidArgument);
    }

    // 경로 transforms의 마지막 원소가 가장 안쪽이다(먼저 적용).
    const Span<const Transform> transforms = paths[path].transforms.View();
    const usize depth = transforms.Size();
    if (depth > MaxPrefabNestingDepth) {
        return Result<ComponentAnchorFrame>::Failure(ErrorCode::CorruptData);
    }

    Transform chain[MaxPrefabNestingDepth];
    for (usize step = 0; step < depth; ++step) {
        chain[step] = transforms[depth - 1 - step];
    }

    return MakeComponentAnchorFrame(Span<const Transform>(chain, depth));
}

Guid DerivePrefabEntityId(const Guid& instance, const Guid& node) noexcept {
    // 주소 = 경로 원소 수(u32 LE — PF3은 0) + NodeGuid(12.4절).
    constexpr usize CountBytes = 4;
    uint8 address[CountBytes + 16] = {};
    const GuidByteArray nodeBytes = GuidBytes(node);
    for (usize index = 0; index < 16; ++index) {
        address[CountBytes + index] = nodeBytes.bytes[index];
    }

    const GuidByteArray instanceBytes = GuidBytes(instance);
    const Span<const uint8> parts[] = {instanceBytes.View(),
                                       Span<const uint8>(address, sizeof(address))};
    return DeriveGuid(StringView(PrefabNodeIdDomain), parts);
}

// PrefabWorld 내부 칸에 닿는 spawn 함수들의 문이다.
struct PrefabSpawnAccess {
    static Result<uint32> Acquire(PrefabWorld& prefabs, AssetId asset,
                                  const AssetLease* lease) noexcept {
        return prefabs.Acquire(asset, lease);
    }

    static void AddLive(PrefabWorld& prefabs, uint32 slot, uint32 count) noexcept {
        prefabs.usages_[slot].live += count;
    }

    static void Release(PrefabWorld& prefabs, uint32 slot, uint32 count) noexcept {
        prefabs.Release(slot, count);
    }

    // 인자 하나를 본다(묶음 전체를 먼저 본다 — 아무것도 바꾸지 않는다).
    static Result<void> CheckParams(const SpawnPrefabParams& params) noexcept {
        if (!params.transform.IsValid()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        // 파생 틀은 지정한 instanceGuid의 정규 틀이어야 한다(16.33.2절 O2 — 발급할 Guid로는 틀을
        // 만들 수 없다).
        if (!params.entityFrame.IsEmpty() &&
            (params.instanceGuid == Guid{} ||
             !IsCanonicalPrefabEntityFrame(params.instanceGuid, params.entityFrame))) {
            Log::Error(LogPrefabSpawn,
                       "Prefab instance {Instance} spawn got an entity frame that is not canonical "
                       "(zero instance id, zero element, longer than {Max}, or only the instance "
                       "id)",
                       params.instanceGuid, MaxPrefabEntityPathDepth);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const bool settles = params.spawnCollision != SpawnCollisionMethod::Default &&
                             params.spawnCollision != SpawnCollisionMethod::AlwaysSpawn;
        if (settles &&
            (params.fromLevel || params.partial != nullptr || !params.attachParent.IsNull())) {
            Log::Error(LogPrefabSpawn,
                       "Prefab instance {Instance} cannot handle spawn collision because its place "
                       "is fixed by a level, a parent, or a partial spawn",
                       params.instanceGuid);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        if (params.partial != nullptr) {
            const Transform identity = Transform::Identity();
            const bool placed = !(params.transform.rotation == identity.rotation) ||
                                !(params.transform.translation == identity.translation) ||
                                !(params.transform.scale == identity.scale) ||
                                !params.attachParent.IsNull();
            if (params.tracked || params.fromLevel || params.overrides != nullptr ||
                !params.entityFrame.IsEmpty() || placed) {
                Log::Error(LogPrefabSpawn,
                           "Prefab instance {Instance} spawns a part of the prefab, which cannot "
                           "be tracked, come from a level, or take overrides, an entity frame, a "
                           "transform, or a parent",
                           params.instanceGuid);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        return Result<void>::Success();
    }

    // 묶음 하나(params와 results는 같은 길이 — results의 instanceGuid는 정해져 있다)를 만든다.
    // 실패하면 그 묶음의 아무것도 남기지 않는다. 편입 단계에 들어간 뒤의 실패는 앞 인스턴스를
    // 남긴다(일괄 spawn 부분 성공 — chunkDone에 성공한 인스턴스 수를 둔다). placed면 편집 열기
    // 길이다(12.7절 — Placed 목록, Entity ID = 저장 값 entityGuid, 다시 매기기·복제 제외 없음,
    // Transform 없음).
    static Result<void> SpawnChunk(PrefabWorld& prefabs,
                                   const SharedPtr<const PrefabArchetype>& shared,
                                   const AssetLease* lease, Span<const SpawnPrefabParams> params,
                                   Span<PrefabSpawnResult> results, Span<ObjectHandle> nodesOut,
                                   Array<PrefabSpawnedNode>* addedOut, bool failGroupIsError,
                                   bool placed, usize& chunkDone, AssetDiagnostic* failure,
                                   const PrefabPlaceOptions* place) noexcept {
        chunkDone = 0;
        const PrefabPlaceReferences* references = place != nullptr ? place->references : nullptr;
        // spawn 중(hook 안 포함) PrefabWorld 소멸을 막는다(소멸자가 깊이를 본다).
        struct SpawningScope {
            uint32& depth;
            explicit SpawningScope(uint32& value) noexcept : depth(value) {
                ++depth;
            }

            ~SpawningScope() {
                --depth;
            }
        } spawning(prefabs.spawning_);
        const PrefabArchetype& archetype = *shared;
        World& world = prefabs.GetWorld();
        Allocator& allocator = prefabs.allocator_;
        const AssetId asset = archetype.Asset();
        // 스크립트가 부른 엔진 함수의 spawn이면 새 객체의 생성 hook이 그 조각 안에서
        // 돈다(EngineRuntime 17.11절). `World.Spawn`은 이미 범위를 열었다.
        const ScriptCreationScope creation(world);
        if (creation.Refusal() != ErrorCode::None) {
            return SpawnFail<void>(failure, creation.Refusal(), asset);
        }

        const Span<const uint32> rootNodes = archetype.Roots();
        const Span<const PrefabNodeInfo> nodeInfo = archetype.NodeInfo();
        const usize count = params.Size();
        const usize rootCount = rootNodes.Size();
        // root 없는 원형(본문 없는 prefab)은 집합이 최상위 추가 Actor를 더할 때만 받는다(실효 root
        // 검사는 대응 뒤 — 16.29.12절 PF7c2a).
        if (rootCount > NumericLimits<uint32>::Max()) {
            return SpawnFail<void>(failure, ErrorCode::CorruptData, asset);
        }

        // 중첩 transform은 root마다 앵커 frame(추적)·구움(추적 않음)으로 적용한다(15.27절 PF6d2).
        // 편집 놓기는 펼친(경로 행이 둘 이상인) 원형을 받지 않는다 — 항등 중첩이어도 본문처럼
        // 놓으면 저장이 중첩을 본문으로 굳힌다(편집 열기는 중첩을 추적 인스턴스로 연다
        // — 15.29.3절).
        const bool pathTransforms = PrefabPathsHoldTransforms(archetype);
        if (placed && archetype.Paths().Size() > 1) {
            Log::Error(LogPrefabSpawn,
                       "Prefab {Prefab} expands nested prefabs; open composed prefabs with "
                       "OpenPrefabAssetForEditing",
                       asset.value);
            return SpawnFail<void>(failure, ErrorCode::Unsupported, asset);
        }

        // 편집 열기 행 채우기(15.29.10절)의 입력 계약이다(placed 하나만 — 해석 전에 본다).
        const Span<const PrefabCrossReference> placeRows =
            placed && references != nullptr ? references->rows : Span<const PrefabCrossReference>{};
        const usize placeAdded = placed && count == 1 && params[0].overrides != nullptr
                                     ? params[0].overrides->added.Size()
                                     : 0;
        if (auto checked =
                CheckPlaceRows(placeRows, references, nodeInfo.Size() + placeAdded, asset);
            !checked) {
            return SpawnFail<void>(failure, checked.Error(), asset);
        }

        // 경로 행마다의 앵커 frame이다(편집기 root 떼기와 같은 함수 — MakePrefabPathAnchorFrame).
        Array<ComponentAnchorFrame> pathFrames(allocator);
        if (pathTransforms) {
            const usize rows = archetype.Paths().Size();
            if (!pathFrames.TryReserve(rows)) {
                return SpawnFail<void>(failure, ErrorCode::OutOfMemory, asset);
            }

            for (usize row = 0; row < rows; ++row) {
                auto frame = MakePrefabPathAnchorFrame(archetype, static_cast<uint32>(row));
                if (!frame) {
                    return SpawnFail<void>(failure, frame.Error(), asset);
                }

                (void)pathFrames.TryPushBack(frame.Value());
            }
        }

        // 묶음 노드 수(원형 노드 + 추가 노드 — 13.6.3절)는 MaxPrefabInstanceNodes 이하다.
        usize chunkNodes = 0;
        for (const SpawnPrefabParams& param : params) {
            chunkNodes +=
                nodeInfo.Size() + (param.overrides != nullptr ? param.overrides->added.Size() : 0);
        }

        if (chunkNodes > MaxPrefabInstanceNodes) {
            Log::Error(LogPrefabSpawn,
                       "Prefab {Prefab} instance has more nodes with its added nodes than an "
                       "instance can hold",
                       asset.value);
            return SpawnFail<void>(failure, ErrorCode::CapacityExceeded, asset,
                                   AssetDiagnosticCode::PrefabOverrideLimit);
        }

        // 0. override 대응(13.6절 1 — 같은 집합 포인터는 대응 하나). planOf[instance]는 plans 위치
        // + 1이고 0은 override 없음이다.
        // 집합 포인터 → plans 위치 + 1 색인이라 서로 다른 집합이 많아도 선형이다.
        Array<UniquePtr<prefab_override_apply::OverridePlan>> plans(allocator);
        // plans 위치마다 올린 집합이다(올리지 않았으면 null — 그 계획은 인자 집합을 본다, 16.36.2절
        // M7). 계획이 가리키므로 spawn 끝까지 산다. 올린 계획이 없으면 비었다.
        Array<UniquePtr<PrefabOverrideSet>> migratedSets(allocator);
        Array<uint32> planOf(allocator);
        HashMap<uptr, uint32> planIndex(allocator);
        if (!planOf.TryResize(count)) {
            return SpawnFail<void>(failure, ErrorCode::OutOfMemory, asset);
        }

        for (usize instance = 0; instance < count; ++instance) {
            const PrefabOverrideSet* set = params[instance].overrides;
            if (set == nullptr) {
                continue;
            }

            if (const uint32* known = planIndex.Find(reinterpret_cast<uptr>(set))) {
                planOf[instance] = *known;
                continue;
            }

            auto made =
                UniquePtr<prefab_override_apply::OverridePlan>::TryMake(allocator, allocator);
            if (!made || !plans.TryPushBack(Move(made.Value()))) {
                return SpawnFail<void>(failure, ErrorCode::OutOfMemory, asset);
            }

            AssetDiagnosticCode rejection = AssetDiagnosticCode::None;
            const bool cooked = prefabs.Configuration() != ClassDefaultsConfiguration::Editor;
            prefab_override_apply::OverridePlan& plan = *plans[plans.Size() - 1];
            if (auto built = prefab_override_apply::BuildOverridePlan(
                    archetype, world.Objects().Types(), *set, cooked, plan, rejection);
                !built) {
                return SpawnFail<void>(failure, built.Error(), asset, rejection);
            }

            // 옛 스키마 버전 항목을 계획 앞에서 올린다(Docs/Design/Prefab/
            // 28-Pf7gOverrideMigration.ko.md 16.36.2절 M1 — 올렸으면 올린 집합으로 계획을 다시
            // 만든다, 적용·추적 기록이 같은 집합을 본다).
            auto migratedSet = UniquePtr<PrefabOverrideSet>::TryMake(allocator, allocator);
            if (!migratedSet) {
                return SpawnFail<void>(failure, ErrorCode::OutOfMemory, asset);
            }

            const prefab_override_apply::OverridePlanLayer layer{&archetype, Guid{}};
            auto migrated = prefab_override_apply::MigrateOverrideSet(
                allocator, world.Objects().Types(),
                Span<const prefab_override_apply::OverridePlanLayer>(&layer, 1), plan, cooked,
                *migratedSet.Value());
            if (!migrated) {
                return SpawnFail<void>(failure, migrated.Error(), asset);
            }

            if (migrated.Value()) {
                if (auto built = prefab_override_apply::BuildOverridePlan(
                        archetype, world.Objects().Types(), *migratedSet.Value(), cooked, plan,
                        rejection);
                    !built) {
                    return SpawnFail<void>(failure, built.Error(), asset, rejection);
                }

                if (!migratedSets.TryResize(plans.Size())) {
                    return SpawnFail<void>(failure, ErrorCode::OutOfMemory, asset);
                }

                migratedSets[plans.Size() - 1] = Move(migratedSet.Value());
            }

            planOf[instance] = static_cast<uint32>(plans.Size());
            if (!planIndex.Insert(reinterpret_cast<uptr>(set), planOf[instance])) {
                return SpawnFail<void>(failure, ErrorCode::OutOfMemory, asset);
            }
        }

        // 일부만 만드는 인스턴스의 계획이다(없으면 null). 하나도 없으면 배열이 비었다.
        Array<UniquePtr<prefab_partial_spawn::PartialPlan>> partials(allocator);
        for (usize instance = 0; instance < count; ++instance) {
            if (params[instance].partial == nullptr) {
                continue;
            }

            auto plan = UniquePtr<prefab_partial_spawn::PartialPlan>::TryMake(allocator, allocator);
            if (!plan || !partials.TryResize(count)) {
                return SpawnFail<void>(failure, ErrorCode::OutOfMemory, asset);
            }

            if (auto built = prefab_partial_spawn::BuildPartialPlan(
                    archetype, *params[instance].partial, *plan.Value());
                !built) {
                return SpawnFail<void>(failure, built.Error(), asset);
            }

            partials[instance] = Move(plan.Value());
        }

        auto partialOf = [&](usize instance) noexcept -> const prefab_partial_spawn::PartialPlan* {
            return partials.IsEmpty() ? nullptr : partials[instance].Get();
        };

        // 인스턴스 루트(실효 노드 번호 — 집합이 있으면 그 대응의 실효 루트, 13.6.2·13.6.3절)와
        // 묶음 안 시작 위치다. root k의 주소 Entity(파생 전 값 — 펼친 원형은 경로로 감싼 값,
        // 15.16절)는 rootGuidOf다.
        auto rootsOf = [&](usize instance) noexcept -> Span<const uint32> {
            if (const auto* partial = partialOf(instance); partial != nullptr) {
                return partial->roots.View();
            }

            return planOf[instance] != 0 ? plans[planOf[instance] - 1]->roots.View() : rootNodes;
        };
        auto rootGuidOf = [&](usize instance, usize k) noexcept -> Guid {
            if (const auto* partial = partialOf(instance); partial != nullptr) {
                return partial->rootGuids[k];
            }

            return planOf[instance] != 0 ? plans[planOf[instance] - 1]->rootGuids[k]
                                         : archetype.NodeEntity(rootNodes[k]);
        };
        Array<usize> rootStart(allocator);
        if (!rootStart.TryReserve(count + 1)) {
            return SpawnFail<void>(failure, ErrorCode::OutOfMemory, asset);
        }

        usize totalRoots = 0;
        for (usize instance = 0; instance < count; ++instance) {
            (void)rootStart.TryPushBack(totalRoots);
            if (rootsOf(instance).IsEmpty()) {
                Log::Error(
                    LogPrefabSpawn,
                    "Prefab {Prefab} instance has no root to spawn (no archetype root and no "
                    "added top-level actor)",
                    asset.value);
                return SpawnFail<void>(failure, ErrorCode::CorruptData, asset);
            }

            totalRoots += rootsOf(instance).Size();
        }

        (void)rootStart.TryPushBack(totalRoots);
        if (totalRoots > NumericLimits<uint32>::Max()) {
            return SpawnFail<void>(failure, ErrorCode::CapacityExceeded, asset);
        }

        auto rootCountOf = [&](usize instance) noexcept {
            return rootStart[instance + 1] - rootStart[instance];
        };

        // 1. 파생 Entity ID(root 순서 — 레벨 지역 값)와 이미 있는 인스턴스(첫 ID의 World 안 값)
        // 확인. 레벨 인스턴스 Level이면 World 안 ID·추적 열쇠를 한 번 더 유도한다(14.7절).
        Array<Guid> entityIds(allocator);
        // ownEntityId가 하나라도 있을 때만 채운다. 새 ID를 받지 않은 것은 빈 값이다.
        Array<Guid> standsFor(allocator);
        bool standsIn = false;
        Array<Guid> keys(allocator);
        // 인스턴스마다 Entity ID를 한 번 더 유도한 레벨 인스턴스다. 없으면 비어 있다.
        Array<Guid> levelInstances(allocator);
        for (usize instance = 0; instance < count; ++instance) {
            standsIn = standsIn || (params[instance].partial != nullptr &&
                                    params[instance].partial->ownEntityId);
        }

        if (!entityIds.TryReserve(totalRoots) || !keys.TryReserve(count) ||
            (standsIn && !standsFor.TryResize(totalRoots)) || !levelInstances.TryReserve(count)) {
            return SpawnFail<void>(failure, ErrorCode::OutOfMemory, asset);
        }

        for (usize instance = 0; instance < count; ++instance) {
            // 구운 레벨 인스턴스의 배치는 저장 값부터 유도한다(Docs/Design/WorldStreaming 3.8절 9 —
            // 셀 Level에는 레벨 인스턴스 Guid가 없어 편입이 유도하지 않는다).
            const Guid embedded = params[instance].levelInstanceGuid;
            const bool ownIds =
                params[instance].partial != nullptr && params[instance].partial->ownEntityId;
            for (usize k = 0; k < rootsOf(instance).Size(); ++k) {
                const Guid node = rootGuidOf(instance, k);
                const Guid derived =
                    placed
                        ? node
                        : WrapLevelInstanceEntity(
                              embedded, PrefabInstanceEntity(results[instance].instanceGuid,
                                                             params[instance].entityFrame, node));
                if (!ownIds) {
                    (void)entityIds.TryPushBack(derived);
                    continue;
                }

                auto fresh = TryNewGuid();
                if (!fresh) {
                    return SpawnFail<void>(failure, fresh.Error(), asset);
                }

                standsFor[entityIds.Size()] = derived;
                (void)entityIds.TryPushBack(fresh.Value());
            }

            auto owner = world.GetLevelInstanceGuid(
                params[instance].level.IsNull() ? world.PersistentLevel() : params[instance].level);
            if (!owner) {
                return SpawnFail<void>(failure, owner.Error(), asset);
            }

            if (ownIds && owner.Value() != Guid{}) {
                Log::Error(LogPrefabSpawn,
                           "Prefab {Prefab} instance {Instance} cannot take entity ids of its own "
                           "in a level that is a level instance",
                           asset.value, results[instance].instanceGuid);
                return SpawnFail<void>(failure, ErrorCode::InvalidArgument, asset);
            }

            // 두 번 유도하면 어느 쪽 Standalone 값과도 다르다. 편집 열기는 저장 값을 그대로 쓴다.
            if (embedded != Guid{} && (placed || owner.Value() != Guid{})) {
                Log::Error(LogPrefabSpawn,
                           "Prefab {Prefab} instance {Instance} carries an embedded level instance "
                           "id, but it is opened for editing or its level is already a level "
                           "instance",
                           asset.value, results[instance].instanceGuid);
                return SpawnFail<void>(failure, ErrorCode::InvalidArgument, asset);
            }

            (void)levelInstances.TryPushBack(embedded != Guid{} ? embedded : owner.Value());
            (void)keys.TryPushBack(PrefabInstanceKey(embedded != Guid{} ? embedded : owner.Value(),
                                                     results[instance].instanceGuid));
            const Guid first = entityIds[rootStart[instance]];
            const Guid worldFirst = WrapLevelInstanceEntity(owner.Value(), first);
            if (!world.FindActorByEntityId(worldFirst).IsNull()) {
                if (placed) {
                    Log::Error(LogPrefabSpawn,
                               "Prefab {Prefab} cannot be opened: an actor with the same entity "
                               "guid is already in this world",
                               asset.value);
                } else {
                    Log::Error(LogPrefabSpawn,
                               "Prefab {Prefab} instance was already spawned in this world with "
                               "the same instance guid or an overlapping entity frame",
                               asset.value);
                }

                return SpawnFail<void>(failure, ErrorCode::AlreadyExists, asset);
            }

            // 같은 instanceGuid의 추적 인스턴스가 살아 있으면 거부한다(첫 루트가 사라져도 항목은
            // 남은 Actor로 산다 — 14.5절).
            if (params[instance].tracked &&
                prefabs.instanceIndex_.Find(keys[instance]) != nullptr) {
                Log::Error(LogPrefabSpawn,
                           "Prefab {Prefab} tracked instance guid is already used by a live "
                           "tracked instance",
                           asset.value);
                return SpawnFail<void>(failure, ErrorCode::AlreadyExists, asset);
            }
        }

        // 2. 장부 항목(새 항목이면 lease 사본). 편입 전 실패는 계수 0인 새 항목을 지운다.
        auto slot = Acquire(prefabs, asset, lease);
        if (!slot) {
            return SpawnFail<void>(failure, slot.Error(), asset);
        }

        auto failIdle = [&](ErrorCode error) noexcept {
            Release(prefabs, slot.Value(), 0);
            return SpawnForward<void>(failure, error, asset);
        };

        // 3. 생성: 인스턴스마다 Stage 하나를 한 transaction에 올리고 한 번 공개한다.
        auto permit = world.BeginExternalCreation();
        if (!permit) {
            return failIdle(permit.Error());
        }

        auto context = permit.Value().CreateContext(allocator);
        if (!context) {
            return failIdle(context.Error());
        }

        ConstructionContext& transaction = *context.Value();
        if (auto origin = transaction.SetCreationOrigin(ObjectOrigin::PrefabNode); !origin) {
            return failIdle(origin.Error());
        }

        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyLoadOptions load;
        load.limits = MakePrefabGraphLimits();
        load.configuration = prefabs.Configuration();
        load.skippedFlags = placed ? 0u : PrefabSpawnSkippedFlags;
        // 편집 열기는 로드다: 함수를 못 찾은 이벤트 바인딩을 버리지 않고 남겨 다시 저장해도 잃지
        // 않는다(ObjectGraph ED24 — 레벨·프리팹 편집기 열기와 같다).
        load.keepUnresolvedEventBindings = placed;
        load.label = "Prefab body";
        load.diagnostic = &code;
        // 형이 바뀐 저장 필드는 놓기가 고른 정책이다(16.41절 H1 — 그 밖의 spawn은 Reject).
        load.retypedField = place != nullptr ? place->retypedField : RetypedFieldPolicy::Reject;
        // 모르는 형식의 값은 읽기 전용으로 여는 편집과 게임만 비운다. 편집기의 그 밖의 spawn은 값을
        // 잃은 채 저장될 수 있어 거부한다.
        if (load.retypedField == RetypedFieldPolicy::SkipAndReport ||
            load.configuration == ClassDefaultsConfiguration::Cooked) {
            load.unknownStructType = UnknownStructTypePolicy::ReportAndClear;
        }

        // Required 검사 진단을 실패로 바꾼다(13.6절 2 — hooks가 없으면 graph가 검사하지 않는다).
        prefab_override_apply::SpawnRequiredHooks requiredHooks;
        requiredHooks.emptiedRequired = archetype.EmptiedRequired();
        load.hooks = &requiredHooks;
        // 인스턴스마다 원형 부분 그래프를 함께 올린다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md
        // 16.38.1절 E5 — 판정·import 타입은 그래프마다).
        Array<UniquePtr<PrefabGraphStage>> stages(allocator);
        // 일부만 만드는 인스턴스가 비운 참조와, 그것으로 지은 연결이다. 없으면 null이다.
        Array<UniquePtr<PrefabDroppedReferences>> dropped(allocator);
        Array<UniquePtr<prefab_partial_spawn::PartialLinks>> links(allocator);
        Array<ObjectHandle> roots(allocator);
        Array<UniquePtr<prefab_override_apply::OverrideApply>> applies(allocator);
        // applyOf[instance]는 applies 위치 + 1이고 0은 override 없음이다.
        Array<uint32> applyOf(allocator);
        if (!stages.TryReserve(count) || !roots.TryReserve(totalRoots) ||
            !dropped.TryResize(partials.Size()) || !links.TryResize(partials.Size()) ||
            !applies.TryReserve(count) || !applyOf.TryResize(count)) {
            return failIdle(ErrorCode::OutOfMemory);
        }

        // 수신자 없는 인스턴스의 override 진단은 끝날 때(성공·실패 모두) 로그로 남긴다.
        struct IssueLog {
            Array<UniquePtr<prefab_override_apply::OverrideApply>>& applies;
            AssetId asset;
            ~IssueLog() {
                for (const UniquePtr<prefab_override_apply::OverrideApply>& apply : applies) {
                    apply->LogLocalIssues(asset);
                }
            }
        } issueLog{applies, asset};
        // 편집 열기 행 쓰기(15.29.10절 — 편집기 구성이라 Cooked 규칙은 꺼 둔다).
        PlaceRowIssues rowIssues(allocator, references, nodeInfo,
                                 count == 1 && planOf[0] != 0 ? plans[planOf[0] - 1]->set : nullptr,
                                 asset);
        prefab_row_write::RowWriter rowWriter(allocator, false, asset, failure,
                                              &PlaceRowIssues::Add, &rowIssues);
        prefab_override_apply::OverrideApply* current = nullptr;
        auto failBody = [&](ErrorCode error) noexcept {
            Release(prefabs, slot.Value(), 0);
            const AssetDiagnosticCode cause =
                current != nullptr && current->FailureCode() != AssetDiagnosticCode::None
                    ? current->FailureCode()
                    : code;
            return SpawnFail<void>(failure, error, asset, cause);
        };
        for (usize instance = 0; instance < count; ++instance) {
            Span<const uint8> skip;
            PrefabGraphAfterFields after = nullptr;
            current = nullptr;
            if (planOf[instance] != 0) {
                skip = plans[planOf[instance] - 1]->skip.View();
                auto apply = UniquePtr<prefab_override_apply::OverrideApply>::TryMake(
                    allocator, allocator, world.Objects(), world.Access(),
                    *plans[planOf[instance] - 1], nodeInfo, PrefabSpawnSkippedFlags,
                    prefabs.Configuration() != ClassDefaultsConfiguration::Editor, &requiredHooks,
                    params[instance].issues);
                if (!apply) {
                    return failBody(apply.Error());
                }

                current = apply.Value().Get();
                if (params[instance].acceptStaleOverrides) {
                    current->AcceptStaleEntries();
                }

                // 진단 경로 번호는 원형 경로 표에서 정한다(15.27절 PF6d3).
                current->SetNodePaths(archetype.NodePaths());
                (void)applies.TryPushBack(Move(apply.Value()));
                applyOf[instance] = static_cast<uint32>(applies.Size());
                after = &prefab_override_apply::OverrideApply::AfterApply;
            } else if (const auto* partial = partialOf(instance); partial != nullptr) {
                skip = partial->skip.View();
            }

            // 빈 본문(노드 0 원형 — 16.29.12절)은 graph가 노드 0개를 담지 못해 Stage할 본문이
            // 없다: 집합 적용만 afterApply 밖에서 돌려 추가 노드를 만든다(root 검사가 집합 없는 빈
            // 본문을 이미 거부했다). stages 자리는 null로 둔다(Commit 뒤 마무리가 건너뛴다).
            UniquePtr<PrefabGraphStage> stage;
            Span<const ObjectHandle> nodes;
            if (nodeInfo.IsEmpty()) {
                // 방어 검사다: 집합 없는 빈 본문은 앞의 실효 root 검사가 CorruptData로 이미
                // 거부한다.
                if (current == nullptr) {
                    Log::Error(LogPrefabSpawn,
                               "Prefab {Prefab} has an empty body but no override set to apply",
                               asset.value);
                    return failBody(ErrorCode::InvalidArgument);
                }

                if (auto applied = current->ApplyStaged(transaction, {}); !applied) {
                    (void)transaction.Fail(applied.Error());
                    return failBody(applied.Error());
                }

                nodes = current->EffectiveNodes();
            } else {
                auto made = UniquePtr<PrefabGraphStage>::TryMake(allocator, allocator);
                if (!made) {
                    return failBody(made.Error());
                }

                stage = Move(made.Value());
                if (partialOf(instance) != nullptr && !skip.IsEmpty()) {
                    auto kept = UniquePtr<PrefabDroppedReferences>::TryMake(allocator, allocator);
                    if (!kept) {
                        return failBody(kept.Error());
                    }

                    dropped[instance] = Move(kept.Value());
                    stage->CollectDropped(*dropped[instance]);
                    requiredHooks.partial = stage.Get();
                }

                if (auto begun = stage->Begin(world.Objects(), world.Objects().Types(),
                                              world.Access(), archetype, load, skip);
                    !begun) {
                    return failBody(begun.Error());
                }

                // 필드 → override 적용(모든 그래프 뒤 한 번) → Required 순서다.
                auto staged = stage->Stage(transaction, after, current);
                requiredHooks.partial = nullptr;
                if (!staged) {
                    return failBody(staged.Error());
                }

                // 실효 노드 = 원형 Stage 노드 + 추가 노드(13.6.3절).
                nodes = current != nullptr ? current->EffectiveNodes() : staged.Value();
                if (current != nullptr && !skip.IsEmpty()) {
                    if (auto reported = current->ReportBodyReferences(*stage); !reported) {
                        (void)transaction.Fail(reported.Error());
                        return failBody(reported.Error());
                    }
                }
            }

            if (!placeRows.IsEmpty()) {
                if (auto written =
                        WritePlaceRows(rowWriter, *references, world, transaction, nodes, asset);
                    !written) {
                    (void)transaction.Fail(written.Error());
                    return failBody(written.Error());
                }
            }

            if (auto joined = world.PrepareActorCluster(transaction, params[instance].level, nodes);
                !joined) {
                (void)transaction.Fail(joined.Error());
                return failBody(joined.Error());
            }

            for (const uint32 root : rootsOf(instance)) {
                (void)roots.TryPushBack(nodes[root]);
            }

            // 저장된 값은 원형과 override 뒤에 쓴다(Docs/Design/SaveGame.ko.md 7.1절 SV-D27).
            if (!placed && world.RestoresSavedValues(params[instance].fromLevel)) {
                const usize first = rootStart[instance];
                const usize rootCount = rootCountOf(instance);
                auto owner = world.GetLevelInstanceGuid(params[instance].level.IsNull()
                                                            ? world.PersistentLevel()
                                                            : params[instance].level);
                auto restored =
                    owner ? world.ApplySavedActorValues(transaction, owner.Value(),
                                                        roots.View().Slice(first, rootCount),
                                                        entityIds.View().Slice(first, rootCount))
                          : Result<void>::Failure(owner.Error());
                if (!restored) {
                    (void)transaction.Fail(restored.Error());
                    return failBody(restored.Error());
                }
            }

            (void)stages.TryPushBack(Move(stage));
        }

        current = nullptr;
        Array<RootRef<Object>> held(allocator);
        if (!held.TryResize(roots.Size())) {
            (void)transaction.Fail(ErrorCode::OutOfMemory);
            return failIdle(ErrorCode::OutOfMemory);
        }

        if (auto committed = transaction.Commit(roots.View(), held.View()); !committed) {
            return failBody(committed.Error());
        }

        // 4. Commit 뒤 정리: 이벤트 바인딩 실패·다시 매기기 실패는 공개한 객체를 장부 밖에서
        // 파괴 요청한다(편입 전 — World::DiscardUnadopted).
        auto discard = [&](ErrorCode error) noexcept {
            world.DiscardUnadopted(held.View());
            Release(prefabs, slot.Value(), 0);
            return SpawnForward<void>(failure, error, asset);
        };
        for (const UniquePtr<PrefabGraphStage>& stage : stages) {
            // 빈 본문 인스턴스는 Stage가 없다(null 자리).
            if (stage.Get() == nullptr) {
                continue;
            }

            if (auto bound = stage->Finish(); !bound) {
                return discard(bound.Error());
            }
        }

        // 편집 열기 weak 행은 게시된 객체에 쓴다(편입 전 — 실패하면 장부 밖에서 버린다).
        if (!placeRows.IsEmpty()) {
            ObjectAccessScope scope(world.Access());
            if (auto restored = rowWriter.RestoreWeak(world.Objects(), world.Access()); !restored) {
                return discard(restored.Error());
            }
        }

        // 다시 매기기: 원형이 SoftEntityId를 담을 수 있거나 집합에 값·key 항목이 있으면(payload 안
        // 값을 미리 모른다) 인스턴스마다 한다. 삭제가 있으면 삭제 노드 값을 지운다(13.6.2절). 편집
        // 놓기는 값이 이미 원형 Entity라 새 값을 발급하지 않고, 집합이 있을 때 지운 노드·만들지
        // 않은 추가 노드 값만 지운다(16.29.12절 PF7c2a — 인스턴스 화면에서 비던 값이 저장되지
        // 않게).
        auto remapOf = [&](usize instance, prefab_override_apply::OverrideApply* apply) noexcept {
            InstanceRemap remap;
            remap.instance = results[instance].instanceGuid;
            remap.frame = params[instance].entityFrame;
            remap.levelInstance = params[instance].levelInstanceGuid;
            remap.nodes = apply != nullptr ? apply->EffectiveNodes() : stages[instance]->Nodes();
            remap.apply = apply;
            remap.archetype = &archetype;
            remap.partial = partialOf(instance);
            if (remap.partial != nullptr && params[instance].partial->ownEntityId) {
                remap.ownIds = entityIds.View().Slice(rootStart[instance], rootCountOf(instance));
            }

            return remap;
        };
        Array<EntityRemap> issued(allocator);
        usize applyIndex = 0;
        for (usize instance = 0; instance < count; ++instance) {
            prefab_override_apply::OverrideApply* apply = nullptr;
            const prefab_override_apply::OverridePlan* plan = nullptr;
            if (planOf[instance] != 0) {
                plan = plans[planOf[instance] - 1].Get();
                apply = applies[applyIndex++].Get();
            }

            if (placed && apply == nullptr) {
                continue;
            }

            const bool entries =
                plan != nullptr && (!plan->set->values.IsEmpty() || !plan->set->keys.IsEmpty() ||
                                    !plan->set->added.IsEmpty());
            if (!archetype.HoldsSoftEntityIds() && !entries) {
                continue;
            }

            {
                InstanceRemap remap = remapOf(instance, apply);
                EntityRemapCallbacks callbacks;
                callbacks.issue = placed ? &KeepPlacedEntity : &IssueInstanceEntity;
                callbacks.user = &remap;
                if (apply != nullptr) {
                    callbacks.deriveExpanded = &AddRemovedEntities;
                    callbacks.cleared = &ReportClearedEntity;
                    callbacks.clearUnmatched = params[instance].clearUnmatchedEntities;
                } else if (remap.partial != nullptr) {
                    callbacks.deriveExpanded = &AddUnspawnedEntities;
                }

                ObjectAccessScope scope(world.Access());
                if (auto remapped = RemapEntities(world.Objects(), world.Objects().Types(),
                                                  world.Access(), remap.nodes, callbacks, issued);
                    !remapped) {
                    return discard(remapped.Error());
                }
            }
        }

        for (usize instance = 0; instance < dropped.Size(); ++instance) {
            if (!dropped[instance] || dropped[instance]->Rows().IsEmpty()) {
                continue;
            }

            auto made =
                UniquePtr<prefab_partial_spawn::PartialLinks>::TryMake(allocator, allocator);
            if (!made) {
                return discard(made.Error());
            }

            links[instance] = Move(made.Value());
            if (auto built = BuildPartialLinks(
                    world, remapOf(instance, nullptr), params[instance].partial->received,
                    *dropped[instance], prefabs.toldUnlinked_, *links[instance]);
                !built) {
                return discard(built.Error());
            }
        }

        // 결과 목록 용량을 편입 전에 확보한다(편입 뒤에는 실패할 곳이 없어야 한다 — 계수를 묶음
        // 전체만큼 올린 뒤 일찍 나가면 남은 인스턴스가 장부 밖에 남는다).
        for (usize instance = 0; instance < count; ++instance) {
            if (!results[instance].actors.TryReserve(results[instance].actors.Size() +
                                                     rootCountOf(instance))) {
                return discard(ErrorCode::OutOfMemory);
            }
        }

        if (addedOut != nullptr && !applies.IsEmpty() &&
            !addedOut->TryReserve(addedOut->Size() + applies[0]->AddedNodes().Size())) {
            return discard(ErrorCode::OutOfMemory);
        }

        // 실효 루트마다 앵커 frame이다(묶음 root 순서 — 원형 노드는 그 노드 경로 행의 frame, 추가
        // 노드는 항등, 15.27절). 경로 transform이 없으면 비운다(편입이 지금 byte 그대로).
        Array<ComponentAnchorFrame> rootFrames(allocator);
        if (pathTransforms) {
            if (!rootFrames.TryReserve(totalRoots)) {
                return discard(ErrorCode::OutOfMemory);
            }

            const Span<const uint32> nodePaths = archetype.NodePaths();
            for (usize instance = 0; instance < count; ++instance) {
                for (const uint32 node : rootsOf(instance)) {
                    (void)rootFrames.TryPushBack(node < nodeInfo.Size()
                                                     ? pathFrames[nodePaths[node]]
                                                     : ComponentAnchorFrame{});
                }
            }
        }

        // 원형에서의 자리와 배치 번호다(Docs/Design/GameNetworking 6.59절). 명단이 있는 레벨의
        // 배치는 명단이 번호를 정하고(6.50절), 편집 World는 복제하지 않는다. 출처를 적지 않는
        // World에서는 서버에서 받은 것만 번호를 쓴다.
        prefab_partial_spawn::AdoptParts adoptParts(allocator);
        const bool numbered = world.Kind() != WorldKind::Editor &&
                              (world.KeepsPrefabOrigins() || !partials.IsEmpty());
        for (usize instance = 0; numbered && instance < count; ++instance) {
            const usize apply = applyOf[instance];
            Span<const ObjectHandle> nodes;
            Span<const ObjectHandle> added;
            if (stages[instance]) {
                nodes = stages[instance]->Nodes();
            }

            if (apply != 0) {
                added = applies[apply - 1]->AddedNodes();
            }

            ObjectAccessScope scope(world.Access());
            if (auto numberedActors = adoptParts.Add(world, archetype, rootsOf(instance), nodes,
                                                     added, params[instance].partial);
                !numberedActors) {
                return discard(numberedActors.Error());
            }
        }

        // 추적 항목(14.5절)도 편입 전에 만들어 표에 넣는다 — 편입 뒤에는 실패할 곳이 없고, 구간
        // 실패의 레코드 제거 통지가 항목을 찾아야 한다. instanceIds[instance]가 그 id다(무효 =
        // 추적 안 함).
        Array<PrefabInstanceId> instanceIds(allocator);
        if (!instanceIds.TryResize(count)) {
            return discard(ErrorCode::OutOfMemory);
        }

        auto dropInstances = [&](usize from) noexcept {
            for (usize instance = from; instance < count; ++instance) {
                if (instanceIds[instance].IsValid()) {
                    prefabs.DropInstance(instanceIds[instance].slot - 1);
                    instanceIds[instance] = PrefabInstanceId{};
                }
            }
        };

        // 올린 집합 출력(16.36.2절 M7)은 편입 전에 출력 allocator로 사본을 만들어 두고 그
        // 인스턴스가 편입된 뒤 옮긴다(실패하면 출력을 건드리지 않는다).
        auto migratedOf = [&](usize instance) noexcept -> const PrefabOverrideSet* {
            const uint32 plan = planOf[instance];
            return plan != 0 && plan <= migratedSets.Size() ? migratedSets[plan - 1].Get()
                                                            : nullptr;
        };
        Array<UniquePtr<PrefabOverrideSet>> migratedOut(allocator);
        if (!migratedSets.IsEmpty()) {
            if (!migratedOut.TryResize(count)) {
                return discard(ErrorCode::OutOfMemory);
            }

            for (usize instance = 0; instance < count; ++instance) {
                PrefabOverrideSet* target = params[instance].migratedOverrides;
                const PrefabOverrideSet* migrated = migratedOf(instance);
                if (target == nullptr || migrated == nullptr) {
                    continue;
                }

                auto staged = UniquePtr<PrefabOverrideSet>::TryMake(
                    allocator, target->addresses.GetAllocator());
                if (!staged) {
                    return discard(staged.Error());
                }

                if (auto copied = CopyPrefabOverrideSet(*migrated, *staged.Value()); !copied) {
                    return discard(copied.Error());
                }

                migratedOut[instance] = Move(staged.Value());
            }
        }

        for (usize instance = 0; instance < count; ++instance) {
            if (!params[instance].tracked) {
                continue;
            }

            const usize recordApply = applyOf[instance];
            const Span<const ObjectHandle> nodes = recordApply != 0
                                                       ? applies[recordApply - 1]->EffectiveNodes()
                                                       : stages[instance]->Nodes();
            const Span<const ObjectHandle> added = recordApply != 0
                                                       ? applies[recordApply - 1]->AddedNodes()
                                                       : Span<const ObjectHandle>{};
            const Span<const PrefabOverrideEntryRef> unapplied =
                recordApply != 0 ? applies[recordApply - 1]->Unapplied()
                                 : Span<const PrefabOverrideEntryRef>{};
            // 항목 Level은 실제로 들어간 Level이다(null이면 편입이 PersistentLevel에 넣는다).
            const ObjectHandle level =
                params[instance].level.IsNull() ? world.PersistentLevel() : params[instance].level;
            const PrefabOverrideSet* applied =
                planOf[instance] != 0 ? plans[planOf[instance] - 1]->set : nullptr;
            auto record = MakeInstanceRecord(
                allocator, shared, params[instance], applied, level, results[instance].instanceGuid,
                keys[instance], nodes.Slice(0, nodeInfo.Size()), added, unapplied,
                roots.View().Slice(rootStart[instance], rootCountOf(instance)));
            if (!record) {
                dropInstances(0);
                return discard(record.Error());
            }

            auto inserted = prefabs.InsertInstance(Move(record.Value()));
            if (!inserted) {
                dropInstances(0);
                return discard(inserted.Error());
            }

            instanceIds[instance] = PrefabInstanceId{
                inserted.Value() + 1, prefabs.instances_[inserted.Value()].generation};
        }

        // 5. 편입: 묶음 전체의 계수를 먼저 올린다(hook 안 spawn이 같은 원형으로 실패해도 이 항목이
        // 지워지지 않게 — 12.5절). 편입하지 못한 인스턴스만큼 내린다.
        // 계수는 인스턴스 실효 루트 수의 합이다(13.6.2절).
        AddLive(prefabs, slot.Value(), static_cast<uint32>(totalRoots));
        for (usize instance = 0; instance < count; ++instance) {
            const SpawnPrefabParams& param = params[instance];
            const usize first = rootStart[instance];
            const usize instanceRoots = rootCountOf(instance);
            const ObjectHandle level = param.level.IsNull() ? world.PersistentLevel() : param.level;
            ActorAdoptGroup group;
            group.actorCount = static_cast<uint32>(instanceRoots);
            // 추적 인스턴스는 앵커(최상위 root relative가 원형 byte 그대로 — 14.6절), 추적하지
            // 않는 실행 중 spawn은 구움(D10), 편집 열기는 Transform 없음이다.
            const PrefabPartialSpawn* partial = param.partial;
            group.transformMode = placed || partial != nullptr ? ActorAdoptTransform::None
                                  : param.tracked              ? ActorAdoptTransform::Anchor
                                                               : ActorAdoptTransform::Bake;
            group.transform = param.transform;
            group.attachParent = param.attachParent;
            group.owner = param.owner;
            group.instigator = param.instigator;
            group.ledgerEntry = slot.Value() + 1;
            group.ledgerInstance = instanceIds[instance].slot;
            // 이미 정해진 자리를 되살리는 것은 막혀도 옮기지 않는다(PhysicsModule 5.7절).
            group.spawnCollision = placed || param.fromLevel || partial != nullptr
                                       ? SpawnCollisionMethod::AlwaysSpawn
                                       : param.spawnCollision;
            ActorAdoptFailure cause = ActorAdoptFailure::None;
            ActorAdoptOptions options;
            options.failureCause = &cause;
            options.level = param.level;
            options.list = placed ? ActorAdoptList::Placed : ActorAdoptList::Spawned;
            options.fromLevel = param.fromLevel;
            options.deferred = partial != nullptr;
            options.received = partial != nullptr && partial->received;
            options.freshIds = !placed && (param.instanceGuid == Guid{} ||
                                           (partial != nullptr && partial->ownEntityId));
            options.entityIds = entityIds.View().Slice(first, instanceRoots);
            options.groups = Span<const ActorAdoptGroup>(&group, 1);
            if (partial != nullptr && partial->ownEntityId) {
                options.standsFor = standsFor.View().Slice(first, instanceRoots);
            }

            if (instance < links.Size() && links[instance]) {
                options.entityLinks = links[instance]->Links();
            }

            if (!rootFrames.IsEmpty() && partial == nullptr) {
                options.rootFrames = rootFrames.View().Slice(first, instanceRoots);
            }

            PrefabAdoption origin;
            if (numbered && !(param.fromLevel && world.GetLevelRosterState(level).kept)) {
                origin.prefab = asset;
                origin.layout = archetype.NetLayout();
                origin.rootCount = static_cast<uint32>(rootCount);
                origin.instance = results[instance].instanceGuid;
                origin.levelInstance = levelInstances[instance];
                origin.customFrame = !param.entityFrame.IsEmpty();
                origin.layered = !archetype.LayeredNested().IsEmpty();
                origin.overridden = param.overrides != nullptr;
                adoptParts.Fill(instance, origin);
                options.prefabParts = &origin;
            }

            // 게임이 만든 인스턴스만 알린다(레벨의 배치는 레벨이 다시 만든다).
            SpawnedPrefabInstance spawned;
            if (!placed && !param.fromLevel && partial == nullptr) {
                spawned.prefab = asset;
                spawned.instance = results[instance].instanceGuid;
                spawned.transform = param.transform;
                spawned.overridden = param.overrides != nullptr;
                spawned.actors = roots.View().Slice(first, instanceRoots);
                options.spawnedPrefab = &spawned;
            }

            uint8 groupFailed = 0;
            const Span<RootRef<Object>> actors = held.View().Slice(first, instanceRoots);
            auto adopted = world.AdoptActors(actors, options, Span<uint8>(&groupFailed, 1));
            if (!adopted) {
                // 이 인스턴스와 뒤 인스턴스는 장부에 없다(편입이 이 인스턴스를 소비했다).
                const usize rest = totalRoots - first;
                world.DiscardUnadopted(held.View().Slice(first, rest));
                Release(prefabs, slot.Value(), static_cast<uint32>(rest));
                dropInstances(instance);
                const AssetDiagnosticCode shear = cause == ActorAdoptFailure::BakeNotRepresentable
                                                      ? AssetDiagnosticCode::PrefabTransformShear
                                                      : AssetDiagnosticCode::None;
                if (shear != AssetDiagnosticCode::None) {
                    Log::Error(LogPrefabSpawn,
                               "Prefab {Prefab} instance transform combined with a root transform "
                               "is a shear, which a transform cannot represent",
                               asset.value);
                }

                return SpawnFail<void>(failure, adopted.Error(), asset, shear);
            }

            if (groupFailed != 0) {
                // 구간 실패: 그 Actor는 파괴됐다(레코드 제거 통지가 계수를 내리고 추적 항목을
                // 지운다).
                if (failGroupIsError) {
                    return SpawnFail<void>(failure,
                                           cause == ActorAdoptFailure::SpawnBlocked
                                               ? ErrorCode::NotFound
                                               : ErrorCode::InvalidArgument,
                                           asset);
                }
            } else {
                // 용량은 편입 전에 확보했다.
                (void)results[instance].actors.TryAppend(
                    Span<const ObjectHandle>(roots.View().Slice(first, instanceRoots)));
                results[instance].instance = instanceIds[instance];
                results[instance].overridesMigrated = migratedOf(instance) != nullptr;
                // 놓기는 인스턴스 하나라 hooks 수가 그 인스턴스의 수다(16.41절 H6).
                results[instance].retypedFields = placed ? requiredHooks.retypedFields : 0;
                if (!migratedOut.IsEmpty() && migratedOut[instance]) {
                    *param.migratedOverrides = Move(*migratedOut[instance]);
                }
            }

            chunkDone = instance + 1;
        }

        // 노드 대응표는 편입이 성공한 뒤에만 쓴다(실패 경로에 파괴된 handle을 남기지 않는다).
        if (!nodesOut.IsEmpty()) {
            const Span<const ObjectHandle> nodes = stages[0]->Nodes();
            for (usize index = 0; index < nodes.Size(); ++index) {
                nodesOut[index] = nodes[index];
            }
        }

        // 추가 노드 대응(set.added 순서 — 만들지 않은 노드는 null handle)은 용량을 편입 전에
        // 확보했다.
        if (addedOut != nullptr && !applies.IsEmpty()) {
            const PrefabOverrideSet& set = *plans[planOf[0] - 1]->set;
            const Span<const ObjectHandle> added = applies[0]->AddedNodes();
            for (usize index = 0; index < added.Size(); ++index) {
                (void)addedOut->TryPushBack(PrefabSpawnedNode{
                    added[index], set.addresses[set.archetypeNodes + index].node});
            }
        }

        return Result<void>::Success();
    }

    // 추적 인스턴스 하나의 항목을 만든다(14.5절 — override 사본·노드 대응표·Actor 목록).
    // nodes는 원형 노드 순서, added는 set.added 순서의 추가 노드 handle, unapplied는 적용하지 못한
    // 항목(16.6절 — 정렬·중복 없음), actors는 실효 루트다. overrides는 적용한 집합이다(올렸으면
    // 올린 집합 — Docs/Design/Prefab/28-Pf7gOverrideMigration.ko.md 16.36.2절 M7, 없으면 null).
    static Result<UniquePtr<PrefabInstanceRecord>>
    MakeInstanceRecord(Allocator& allocator, const SharedPtr<const PrefabArchetype>& shared,
                       const SpawnPrefabParams& param, const PrefabOverrideSet* overrides,
                       ObjectHandle level, const Guid& instanceGuid, const Guid& key,
                       Span<const ObjectHandle> nodes, Span<const ObjectHandle> added,
                       Span<const PrefabOverrideEntryRef> unapplied,
                       Span<const ObjectHandle> actors) noexcept {
        using Out = Result<UniquePtr<PrefabInstanceRecord>>;
        auto made = UniquePtr<PrefabInstanceRecord>::TryMake(allocator, allocator);
        if (!made) {
            return Out::Failure(made.Error());
        }

        PrefabInstanceRecord& record = *made.Value();
        record.instanceGuid = instanceGuid;
        record.levelInstanceGuid = param.levelInstanceGuid;
        record.key = key;
        record.asset = shared->Asset();
        record.resolvedRevision = shared->ResolvedRevision();
        record.archetype = shared;
        record.level = level;
        record.transform = param.transform;
        record.attachParent = param.attachParent;
#if ROCKS_WITH_EDITOR_DATA
        record.folderId = param.folderId;
        if (auto named = record.label.TryAssign(param.label); !named) {
            return Out::Failure(named.Error());
        }
#endif

        if (overrides != nullptr) {
            if (auto copied = CopyPrefabOverrideSet(*overrides, record.overrides); !copied) {
                return Out::Failure(copied.Error());
            }
        }

        if (!record.entityFrame.TryAppend(param.entityFrame) || !record.nodes.TryAppend(nodes) ||
            !record.actors.TryAppend(actors) || !record.unapplied.TryAppend(unapplied) ||
            !record.added.TryReserve(added.Size())) {
            return Out::Failure(ErrorCode::OutOfMemory);
        }

        if (overrides != nullptr) {
            const PrefabOverrideSet& set = *overrides;
            for (usize index = 0; index < added.Size(); ++index) {
                (void)record.added.TryPushBack(PrefabSpawnedNode{
                    added[index], set.addresses[set.archetypeNodes + index].node});
            }
        }

        record.liveActors = static_cast<uint32>(actors.Size());
        return Out::Success(Move(made.Value()));
    }

    // 추적 인스턴스의 앵커를 옮긴다(14.6절 — 앵커 있는 root만, World::SetComponentAnchors가 모두
    // 검사한 뒤 바꾸므로 실패하면 아무것도 바뀌지 않는다).
    static Result<void> MoveInstance(PrefabWorld& prefabs, PrefabInstanceId instance,
                                     const Transform& transform) noexcept {
        if (prefabs.FindInstance(instance) == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        PrefabInstanceRecord& record = *prefabs.instances_[instance.slot - 1].record;
        World& world = prefabs.GetWorld();
        Array<ObjectHandle> anchoredRoots(prefabs.allocator_);
        if (!anchoredRoots.TryReserve(record.actors.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const ObjectHandle actor : record.actors) {
            if (!world.HasActor(actor) || world.IsPendingDestroy(actor)) {
                continue;
            }

            auto rootComponent = world.With<Actor>(
                actor, [](Actor& value) noexcept { return value.RootComponent(); });
            // 파괴 대기 root component(Actor는 살아 있음)는 Actor처럼 건너뛴다.
            if (!rootComponent || rootComponent.Value().IsNull() ||
                world.IsPendingDestroy(rootComponent.Value())) {
                continue;
            }

            // 앵커 없는 root(부착을 바꿔 앵커가 지워짐 등)는 옮기지 않는다.
            if (!world.GetComponentAnchor(rootComponent.Value())) {
                continue;
            }

            (void)anchoredRoots.TryPushBack(rootComponent.Value());
        }

        if (auto moved = world.SetComponentAnchors(
                Span<const ObjectHandle>(anchoredRoots.Data(), anchoredRoots.Size()), transform);
            !moved) {
            Log::Error(LogPrefabSpawn,
                       "Prefab {Prefab} tracked instance could not move its roots; no root was "
                       "moved",
                       record.asset.value);
            return moved;
        }

        record.transform = transform;
        return Result<void>::Success();
    }

#if ROCKS_WITH_EDITOR_DATA
    static Result<void> SetListing(PrefabWorld& prefabs, PrefabInstanceId instance,
                                   StringView label, const Guid& folder) noexcept {
        if (prefabs.FindInstance(instance) == nullptr) {
            return Result<void>::Failure(ErrorCode::StaleHandle);
        }

        PrefabInstanceRecord& record = *prefabs.instances_[instance.slot - 1].record;
        if (auto named = record.label.TryAssign(label); !named) {
            return named;
        }

        record.folderId = folder;
        return Result<void>::Success();
    }
#endif

    // 인자 검사·instanceGuid 발급을 마친 결과 자리를 만든다.
    // overrides 집합마다 검증을 한 번 한다(13.6절 1 — 같은 포인터는 앞 인스턴스가 봤다: seen).
    // failure는 검증 진단을 받는다.
    // 층 원형(layered 비지 않음 — Docs/Design/Prefab 15.29.15절)은 추적 spawn만 받고 집합의
    // NestedInstance 추가 노드 목록(순서·NodeGuid·prefab·transform)이 층 표와 같아야 한다.
    static Result<void> CheckOverrides(Allocator& allocator, const SpawnPrefabParams& param,
                                       Span<const PrefabLayeredNested> layered, HashSet<uptr>& seen,
                                       AssetDiagnostic* failure) noexcept {
        const PrefabOverrideSet* set = param.overrides;
        // instanceGuid를 spawn이 발급할 자리면 아직 0이다(로그에 그 뜻을 적는다).
        auto layeredMismatch = [&](StringView what) noexcept {
            Log::Error(LogPrefabSpawn,
                       "Prefab instance {Instance} (zero when the spawn issues the id) layered "
                       "archetype does not match the overrides' nested instances: {What}",
                       param.instanceGuid, what);
            if (failure != nullptr) {
                failure->code = AssetDiagnosticCode::PrefabOverridePathInvalid;
                failure->error = ErrorCode::InvalidArgument;
            }

            return Result<void>::Failure(ErrorCode::InvalidArgument);
        };
        if (!layered.IsEmpty()) {
            if (set == nullptr) {
                return layeredMismatch("the spawn has no overrides");
            }

            if (!param.tracked) {
                return layeredMismatch("the spawn is not tracked");
            }
        }

        if (set == nullptr) {
            return Result<void>::Success();
        }

        // 올린 집합 출력은 입력 집합과 다른 객체여야 한다(spawn이 끝날 때까지 입력을 읽는다).
        if (param.migratedOverrides == set) {
            Log::Error(LogPrefabSpawn,
                       "Prefab instance {Instance} migrated overrides output is the overrides "
                       "input itself",
                       param.instanceGuid);
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        auto added = seen.Add(reinterpret_cast<uptr>(set));
        if (!added) {
            return Result<void>::Failure(added.Error());
        }

        if (added.Value() == InsertOutcome::AlreadyPresent) {
            return Result<void>::Success();
        }

        if (auto valid =
                ValidatePrefabOverrideSet(allocator, *set, PrefabOverrideSource::Caller, failure);
            !valid) {
            return valid;
        }

        // 층 원형: 집합 NestedInstance 목록이 층 표와 같아야 한다.
        if (!layered.IsEmpty()) {
            StringView reason;
            if (!MatchPrefabLayeredNested(layered, *set, &reason)) {
                return layeredMismatch(reason);
            }

            return Result<void>::Success();
        }

        // 추가 중첩 인스턴스는 prefab 에셋의 집합에만 있다(P6-D8 — 인스턴스·배치 집합은 거부).
        for (const PrefabAddedNode& node : set->added) {
            if (node.kind == PrefabAddedNodeKind::NestedInstance) {
                Log::Error(LogPrefabSpawn,
                           "Prefab instance {Instance} overrides add a nested prefab instance, "
                           "which only a prefab asset can hold; make a variant instead",
                           param.instanceGuid);
                if (failure != nullptr) {
                    failure->code = AssetDiagnosticCode::PrefabOverridePathInvalid;
                    failure->error = ErrorCode::Unsupported;
                }

                return Result<void>::Failure(ErrorCode::Unsupported);
            }
        }

        return Result<void>::Success();
    }

    // layered는 원형 LayeredNested()다(lease 길은 캐시 원형이라 늘 빈다).
    static Result<void> PrepareResults(Allocator& allocator, Span<const SpawnPrefabParams> params,
                                       Array<PrefabSpawnResult>& out, AssetDiagnostic* failure,
                                       Span<const PrefabLayeredNested> layered = {}) noexcept {
        out.Clear();
        if (!out.TryReserve(params.Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        // 집합 포인터·지정 instanceGuid 중복은 해시로 본다(큰 묶음도 선형).
        HashSet<uptr> seenSets(allocator);
        HashSet<Guid> givenGuids(allocator);
        for (const SpawnPrefabParams& param : params) {
            if (auto checked = CheckParams(param); !checked) {
                return checked;
            }

            if (auto checked = CheckOverrides(allocator, param, layered, seenSets, failure);
                !checked) {
                return checked;
            }

            if (param.instanceGuid == Guid{}) {
                continue;
            }

            // 일괄 spawn 안 지정 Guid는 Level과 무관하게 하나다(추적 열쇠가 레벨 인스턴스로 달라도
            // 같은 Guid는 거부 — 배치 spawn은 Level마다 따로 부른다, 14.7절).
            auto added = givenGuids.Add(param.instanceGuid);
            if (!added) {
                return Result<void>::Failure(added.Error());
            }

            if (added.Value() == InsertOutcome::AlreadyPresent) {
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }

        for (const SpawnPrefabParams& param : params) {
            PrefabSpawnResult result(allocator);
            result.instanceGuid = param.instanceGuid;
            if (result.instanceGuid == Guid{}) {
                auto fresh = TryNewGuid();
                if (!fresh) {
                    return Result<void>::Failure(fresh.Error());
                }

                result.instanceGuid = fresh.Value();
            }

            (void)out.TryPushBack(Move(result));
        }

        return Result<void>::Success();
    }

    // lease의 원형을 조회 길에서 얻는다(대표 에셋이 PrefabAsset이어야 한다). lease 검사만 lease
    // borrow 안에서 하고, 원형은 borrow 밖에서 GetPrefabArchetypeById로 구한다(구성 칸 있는
    // prefab의 걷기·펼치기가 공급 borrow를 다시 연다 — 15.26절). 호출자가 lease를 쥐므로 게임
    // 공급의 상주 lease는 성공한다.
    static Result<SharedPtr<const PrefabArchetype>>
    ArchetypeOf(PrefabWorld& prefabs, const AssetLease& lease, AssetDiagnostic* failure) noexcept {
        using Out = SharedPtr<const PrefabArchetype>;
        AssetManager* assets = prefabs.Assets();
        if (assets == nullptr) {
            return SpawnFail<Out>(failure, ErrorCode::Unsupported, lease.Asset());
        }

        Result<void> checked = Result<void>::Failure(ErrorCode::StaleHandle);
        auto opened = assets->With(lease, [&](ObjectHandle object) noexcept {
            ObjectRegistry& registry = assets->Registry();
            const ObjectAccessContext access = registry.OwnerAccess();
            auto prefab = registry.Resolve<PrefabAsset>(access, object);
            if (!prefab) {
                checked = Result<void>::Failure(prefab.Error());
                return;
            }

            checked = Result<void>::Success();
        });
        if (!opened) {
            return SpawnFail<Out>(failure, opened.Error(), lease.Asset());
        }

        if (!checked) {
            return SpawnFail<Out>(failure, checked.Error(), lease.Asset());
        }

        return GetPrefabArchetypeById(prefabs.Cache(), MakeResidentPrefabResolveSources(prefabs),
                                      prefabs.allocator_, prefabs.GetWorld().Objects().Types(),
                                      prefabs.Configuration(), lease.Asset(), failure);
    }

    // 원형 구성이 PrefabWorld 구성과 같은지다(판정이 구성에 묶인다 — 12.3절).
    static Result<void> CheckConfiguration(PrefabWorld& prefabs, const PrefabArchetype& archetype,
                                           AssetDiagnostic* failure) noexcept {
        if (archetype.Configuration() != prefabs.Configuration()) {
            Log::Error(LogPrefabSpawn,
                       "Prefab {Prefab} archetype was resolved for another configuration than this "
                       "prefab world",
                       archetype.Asset().value);
            return SpawnFail<void>(failure, ErrorCode::InvalidArgument, archetype.Asset());
        }

        return Result<void>::Success();
    }

    static Result<void> Batch(PrefabWorld& prefabs, const SharedPtr<const PrefabArchetype>& shared,
                              const AssetLease* lease, Span<const SpawnPrefabParams> params,
                              Array<PrefabSpawnResult>& out, AssetDiagnostic* failure) noexcept {
        const PrefabArchetype& archetype = *shared;
        // out은 이미 인스턴스 수만큼 채워져 있다. 끝나면 만든 인스턴스까지만 남긴다. 묶음은
        // 인스턴스 노드 수(원형 노드 + 추가 노드 — 13.6.3절)의 합이 MaxPrefabInstanceNodes를 넘지
        // 않게 앞에서 부터 나눈다.
        auto nodesOf = [&](const SpawnPrefabParams& param) noexcept {
            const usize added = param.overrides != nullptr ? param.overrides->added.Size() : 0;
            const usize nodes = archetype.NodeInfo().Size() + added;
            return nodes == 0 ? usize{1} : nodes;
        };
        usize done = 0;
        while (done < params.Size()) {
            usize take = 0;
            usize nodes = 0;
            while (done + take < params.Size() &&
                   nodes + nodesOf(params[done + take]) <= MaxPrefabInstanceNodes) {
                nodes += nodesOf(params[done + take]);
                ++take;
            }

            // 인스턴스 하나가 상한을 넘으면 그 하나로 묶어 SpawnChunk가 거부한다.
            take = take == 0 ? 1 : take;

            usize chunkDone = 0;
            auto made = SpawnChunk(prefabs, shared, lease, params.Slice(done, take),
                                   out.View().Slice(done, take), {}, nullptr, false, false,
                                   chunkDone, failure, nullptr);
            if (!made) {
                const usize kept = done + chunkDone;
                (void)out.TryRemoveAt(kept, out.Size() - kept);
                return made;
            }

            done += take;
        }

        return Result<void>::Success();
    }
};

PrefabWorld::PrefabWorld(Allocator& allocator, const PrefabWorldDesc& desc) noexcept
    : allocator_(allocator), world_(desc.world), cache_(desc.cache), assets_(desc.assets),
      configuration_(desc.configuration), usages_(allocator), free_(allocator), index_(allocator),
      instances_(allocator), freeInstances_(allocator), instanceIndex_(allocator),
      toldUnlinked_(allocator) {
}

PrefabWorld::~PrefabWorld() {
    if (spawning_ != 0) {
        platform::Fatal("PrefabWorld was destroyed while a spawn was in progress");
    }

    if (bound_) {
        if (auto removed =
                world_->RemoveRegenerationHandleListener(&PrefabWorld::OnRegenerationRemap, this);
            !removed) {
            Log::Error(LogPrefabSpawn,
                       "Prefab world could not remove its regeneration handle listener ({Error}); "
                       "a later script regeneration would call a destroyed prefab world",
                       ErrorCodeName(removed.Error()));
        }

        world_->UnbindActorLedger();
    }

    // 추적 항목을 버리고 남은 lease를 반납한다(OnRelease와 같은 순서 — 장부가 풀려 더 통지가
    // 없다).
    instanceIndex_.Clear();
    instances_.Clear();
    usages_.Clear();
}

Result<UniquePtr<PrefabWorld>> PrefabWorld::Create(Allocator& allocator,
                                                   const PrefabWorldDesc& desc) noexcept {
    using Out = Result<UniquePtr<PrefabWorld>>;
    if (desc.world == nullptr || desc.cache == nullptr) {
        return Out::Failure(ErrorCode::InvalidArgument);
    }

    auto made = UniquePtr<PrefabWorld>::TryMake(allocator, allocator, desc);
    if (!made) {
        return Out::Failure(made.Error());
    }

    if (auto bound = desc.world->BindActorLedger(&PrefabWorld::OnRelease, made.Value().Get());
        !bound) {
        return Out::Failure(bound.Error());
    }

    // 재생성이 추적 항목의 handle을 옮긴다(ScriptRuntime 32장 32.79절 c6b-D2).
    if (auto listening = desc.world->AddRegenerationHandleListener(
            &PrefabWorld::OnRegenerationRemap, made.Value().Get());
        !listening) {
        desc.world->UnbindActorLedger();
        return Out::Failure(listening.Error());
    }

    made.Value()->bound_ = true;
    return Out::Success(Move(made.Value()));
}

uint32 PrefabWorld::LiveActors(AssetId asset) const noexcept {
    const uint32* slot = index_.Find(asset.value);
    return slot != nullptr ? usages_[*slot].live : 0;
}

bool PrefabWorld::HoldsLease(AssetId asset) const noexcept {
    const uint32* slot = index_.Find(asset.value);
    return slot != nullptr && usages_[*slot].lease.IsValid();
}

const PrefabInstanceRecord* PrefabWorld::FindInstance(PrefabInstanceId id) const noexcept {
    if (!id.IsValid() || id.slot > instances_.Size()) {
        return nullptr;
    }

    const InstanceSlot& entry = instances_[id.slot - 1];
    return entry.record.Get() != nullptr && entry.generation == id.generation ? entry.record.Get()
                                                                              : nullptr;
}

Result<bool> PrefabWorld::ForgetUnappliedEntry(PrefabInstanceId id,
                                               PrefabOverrideEntryRef entry) noexcept {
    if (FindInstance(id) == nullptr) {
        return Result<bool>::Failure(ErrorCode::StaleHandle);
    }

    // 표는 (kind, entry) 순 정렬·중복 없음이다(PF7a1a) — 이진 탐색으로 찾는다.
    Array<PrefabOverrideEntryRef>& table = instances_[id.slot - 1].record->unapplied;
    usize low = 0;
    usize high = table.Size();
    while (low < high) {
        const usize middle = low + (high - low) / 2;
        if (table[middle] < entry) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }

    if (low == table.Size() || !(table[low] == entry)) {
        return Result<bool>::Success(false);
    }

    // 줄이기는 할당하지 않아 실패하지 않는다.
    (void)table.TryRemoveAt(low);
    return Result<bool>::Success(true);
}

Result<void>
PrefabWorld::RebindInstanceArchetype(PrefabInstanceId id,
                                     SharedPtr<const PrefabArchetype> archetype) noexcept {
    if (FindInstance(id) == nullptr) {
        return Result<void>::Failure(ErrorCode::StaleHandle);
    }

    PrefabInstanceRecord& record = *instances_[id.slot - 1].record;
    const PrefabArchetype* next = archetype.Get();
    const PrefabArchetype* current = record.archetype.Get();
    if (next == nullptr || current == nullptr || next->Asset() != record.asset ||
        next->Configuration() != current->Configuration()) {
        Log::Error(LogPrefabSpawn,
                   "Prefab instance {Instance} archetype rebind needs an archetype of the same "
                   "prefab {Prefab} and configuration",
                   record.instanceGuid, record.asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    auto same = SamePrefabArchetypeShape(allocator_, *current, *next);
    if (!same) {
        return Result<void>::Failure(same.Error());
    }

    if (!same.Value()) {
        Log::Error(
            LogPrefabSpawn,
            "Prefab instance {Instance} archetype rebind got an archetype of prefab {Prefab} "
            "with another node shape; the instance node handles would not match",
            record.instanceGuid, record.asset.value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    record.resolvedRevision = next->ResolvedRevision();
    record.archetype = Move(archetype);
    return Result<void>::Success();
}

PrefabInstanceId PrefabWorld::FindInstanceByGuid(const Guid& key) const noexcept {
    const uint32* slot = instanceIndex_.Find(key);
    return slot != nullptr ? PrefabInstanceId{*slot + 1, instances_[*slot].generation}
                           : PrefabInstanceId{};
}

PrefabInstanceId PrefabWorld::InstanceOf(ObjectHandle actor) const noexcept {
    const uint32 value = world_->GetActorLedgerInstance(actor);
    if (value == 0 || value > instances_.Size() || instances_[value - 1].record.Get() == nullptr) {
        return PrefabInstanceId{};
    }

    return PrefabInstanceId{value, instances_[value - 1].generation};
}

Result<void> PrefabWorld::CollectInstances(ObjectHandle level,
                                           Array<PrefabInstanceId>& out) const noexcept {
    out.Clear();
    for (usize index = 0; index < instances_.Size(); ++index) {
        const InstanceSlot& entry = instances_[index];
        if (entry.record.Get() == nullptr || entry.record->level != level) {
            continue;
        }

        if (!out.TryPushBack(PrefabInstanceId{static_cast<uint32>(index + 1), entry.generation})) {
            out.Clear();
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    out.Sort([this](const PrefabInstanceId& left, const PrefabInstanceId& right) noexcept {
        return GuidLess(instances_[left.slot - 1].record->instanceGuid,
                        instances_[right.slot - 1].record->instanceGuid);
    });
    return Result<void>::Success();
}

Result<uint32> PrefabWorld::InsertInstance(UniquePtr<PrefabInstanceRecord> record) noexcept {
    auto slot = TakeInstanceSlot(record->key);
    if (slot) {
        instances_[slot.Value()].record = Move(record);
    }

    return slot;
}

Result<uint32> PrefabWorld::TakeInstanceSlot(const Guid& key) noexcept {
    if (instanceIndex_.Find(key) != nullptr) {
        return Result<uint32>::Failure(ErrorCode::AlreadyExists);
    }

    // 빈 자리를 다시 쓰거나 끝에 하나 더한다(Actor 칸 = 자리 번호 + 1이라 uint32 최댓값 − 1까지).
    const bool reuse = !freeInstances_.IsEmpty();
    uint32 slot = 0;
    if (reuse) {
        slot = freeInstances_[freeInstances_.Size() - 1];
    } else {
        if (instances_.Size() >= NumericLimits<uint32>::Max() - 1) {
            return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
        }

        slot = static_cast<uint32>(instances_.Size());
        if (!instances_.TryPushBack(InstanceSlot{})) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto inserted = instanceIndex_.Insert(key, slot); !inserted) {
        if (!reuse) {
            (void)instances_.TryRemoveAt(slot);
        }

        return Result<uint32>::Failure(inserted.Error());
    }

    if (reuse) {
        (void)freeInstances_.TryRemoveAt(freeInstances_.Size() - 1);
    }

    return Result<uint32>::Success(slot);
}

void PrefabWorld::ReleaseInstanceActor(uint32 slot) noexcept {
    if (slot >= instances_.Size() || instances_[slot].record.Get() == nullptr ||
        instances_[slot].record->liveActors == 0) {
        Log::Error(LogPrefabSpawn,
                   "Prefab world was notified about tracked instance {Instance} that it does not "
                   "count",
                   slot + 1);
        return;
    }

    PrefabInstanceRecord& record = *instances_[slot].record;
    --record.liveActors;
    if (record.liveActors == 0) {
        DropInstance(slot);
    }
}

void PrefabWorld::DropInstance(uint32 slot) noexcept {
    InstanceSlot& entry = instances_[slot];
    if (entry.record.Get() == nullptr) {
        return;
    }

    // 항목을 지운다(사본·대응표 해제 — 통지 안에서도 된다). 비우기의 할당 실패는 없다.
    (void)instanceIndex_.Erase(entry.record->key);
    UniquePtr<PrefabInstanceRecord> released = Move(entry.record);
    ++entry.generation;
    if (!freeInstances_.TryPushBack(slot)) {
        // 빈 자리 목록이 자라지 못했다 — 그 자리는 다시 쓰지 않는다(표는 맞다).
        Log::Warning(LogPrefabSpawn,
                     "Prefab world could not recycle a tracked instance slot; it is skipped");
    }
}

void PrefabWorld::OnRelease(ObjectHandle, uint32 entry, uint32 instance, void* user) noexcept {
    auto* prefabs = static_cast<PrefabWorld*>(user);
    if (instance != 0) {
        prefabs->ReleaseInstanceActor(instance - 1);
    }

    const uint32 slot = entry - 1;
    if (slot >= prefabs->usages_.Size() || !prefabs->usages_[slot].used ||
        prefabs->usages_[slot].live == 0) {
        Log::Error(LogPrefabSpawn,
                   "Prefab world ledger was notified about entry {Entry} that it does not count",
                   entry);
        return;
    }

    prefabs->Release(slot, 1);
}

Result<uint32> PrefabWorld::Acquire(AssetId asset, const AssetLease* lease) noexcept {
    if (const uint32* found = index_.Find(asset.value)) {
        // lease 없는 spawn(SpawnPrefabArchetype)이 만든 항목에 lease spawn이 오면 그 lease 사본을
        // 채운다(상주가 spawn한 Actor 수명을 따르게 — 3.9절).
        Usage& usage = usages_[*found];
        if (lease != nullptr && !usage.lease.IsValid()) {
            auto duplicated = assets_->DuplicateLease(*lease);
            if (!duplicated) {
                return Result<uint32>::Failure(duplicated.Error());
            }

            usage.lease = Move(duplicated.Value());
        }

        return Result<uint32>::Success(*found);
    }

    AssetLease copy;
    if (lease != nullptr) {
        auto duplicated = assets_->DuplicateLease(*lease);
        if (!duplicated) {
            return Result<uint32>::Failure(duplicated.Error());
        }

        copy = Move(duplicated.Value());
    }

    // 빈 자리를 다시 쓰거나 끝에 하나 더한다(장부 칸 = 자리 번호 + 1이라 uint32 최댓값 − 1까지).
    const bool reuse = !free_.IsEmpty();
    uint32 slot = 0;
    if (reuse) {
        slot = free_[free_.Size() - 1];
    } else {
        if (usages_.Size() >= NumericLimits<uint32>::Max() - 1) {
            return Result<uint32>::Failure(ErrorCode::CapacityExceeded);
        }

        slot = static_cast<uint32>(usages_.Size());
        if (!usages_.TryPushBack(Usage{})) {
            return Result<uint32>::Failure(ErrorCode::OutOfMemory);
        }
    }

    if (auto inserted = index_.Insert(asset.value, slot); !inserted) {
        if (!reuse) {
            (void)usages_.TryRemoveAt(slot);
        }

        return Result<uint32>::Failure(inserted.Error());
    }

    if (reuse) {
        (void)free_.TryRemoveAt(free_.Size() - 1);
    }

    Usage& usage = usages_[slot];
    usage.asset = asset;
    usage.lease = Move(copy);
    usage.live = 0;
    usage.used = true;
    return Result<uint32>::Success(slot);
}

void PrefabWorld::Release(uint32 slot, uint32 count) noexcept {
    Usage& usage = usages_[slot];
    if (count > usage.live) {
        // 장부 계약 위반이다(센 것보다 많이 내린다) — 0으로 두고 항목을 지운다.
        Log::Error(LogPrefabSpawn,
                   "Prefab world ledger released {Count} actors from entry {Entry} that counts "
                   "only {Live}",
                   count, slot + 1, usage.live);
        usage.live = 0;
    } else {
        usage.live -= count;
    }

    if (usage.live != 0) {
        return;
    }

    // 자리를 비운다(lease 반납 — 통지 안에서도 된다, 12.2.3절). 비우기의 할당 실패는 없다.
    (void)index_.Erase(usage.asset.value);
    AssetLease released = Move(usage.lease);
    usage = Usage{};
    if (!free_.TryPushBack(slot)) {
        // 빈 자리 목록이 자라지 못했다 — 그 자리는 다시 쓰지 않는다(장부는 맞다).
        Log::Warning(LogPrefabSpawn, "Prefab world could not recycle a ledger slot; it is skipped");
    }
}

Result<void> SetPrefabInstanceTransform(PrefabWorld& prefabs, PrefabInstanceId instance,
                                        const Transform& transform) noexcept {
    if (!transform.IsValid()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!instance.IsValid()) {
        Log::Error(LogPrefabSpawn,
                   "Prefab instance transform needs a tracked instance; an untracked spawn bakes "
                   "its transform into the roots");
        return Result<void>::Failure(ErrorCode::Unsupported);
    }

    return PrefabSpawnAccess::MoveInstance(prefabs, instance, transform);
}

#if ROCKS_WITH_EDITOR_DATA
Result<void> SetPrefabInstanceListing(PrefabWorld& prefabs, PrefabInstanceId instance,
                                      StringView label, const Guid& folder) noexcept {
    return instance.IsValid() ? PrefabSpawnAccess::SetListing(prefabs, instance, label, folder)
                              : Result<void>::Failure(ErrorCode::Unsupported);
}
#endif

Result<ObjectHandle> FindPrefabNode(const PrefabWorld& prefabs, PrefabInstanceId instance,
                                    const Guid& node) noexcept {
    return FindPrefabNode(prefabs, instance, Span<const Guid>(), node);
}

Result<ObjectHandle> FindPrefabNode(const PrefabWorld& prefabs, PrefabInstanceId instance,
                                    const PrefabNodeAddress& address) noexcept {
    return FindPrefabNode(prefabs, instance, address.instancePath.View(), address.node);
}

Result<ObjectHandle> FindPrefabNode(const PrefabWorld& prefabs, PrefabInstanceId instance,
                                    Span<const Guid> path, const Guid& node) noexcept {
    using Out = Result<ObjectHandle>;
    if (!instance.IsValid()) {
        Log::Error(LogPrefabSpawn,
                   "Prefab node lookup needs a tracked instance; an untracked spawn keeps no node "
                   "table (PrefabNodeLookupUntracked)");
        return Out::Failure(ErrorCode::Unsupported);
    }

    const PrefabInstanceRecord* record = prefabs.FindInstance(instance);
    if (record == nullptr) {
        return Out::Failure(ErrorCode::StaleHandle);
    }

    // 원형 노드는 원형 주소(경로, NodeGuid)로, 추가 노드(빈 경로만)는 added의 NodeGuid로 찾는다.
    ObjectHandle handle;
    bool known = false;
    if (auto index = record->archetype->FindNode(path, node)) {
        known = true;
        handle =
            index.Value() < record->nodes.Size() ? record->nodes[index.Value()] : ObjectHandle{};
    } else if (path.IsEmpty()) {
        for (const PrefabSpawnedNode& added : record->added) {
            if (added.node == node) {
                known = true;
                handle = added.handle;
                break;
            }
        }

        // 추가 Object 노드의 선언 subobject(집합 항목이 없는 것 — 펼치기 노드
        // PrefabSubobjectNodeGuid(G, id), Docs/Design/Prefab 15.29.11절)다.
        if (!known) {
            auto found = FindAddedSubobject(prefabs.GetWorld(), *record, node, known);
            if (!found) {
                return Out::Failure(found.Error());
            }

            handle = found.Value();
        }
    }

    if (!known || handle.IsNull()) {
        return Out::Failure(ErrorCode::NotFound);
    }

    // Registry 파괴 요청(Settle 뒤 회수 전)도 지운 노드다(수집 판정의 Resolve와 같다).
    World& world = prefabs.GetWorld();
    auto lifecycle = world.Objects().InspectLifecycle(world.Access(), handle);
    if (!lifecycle) {
        return Out::Failure(lifecycle.Error());
    }

    if (lifecycle.Value() != ObjectLifecycle::Alive || world.IsPendingDestroy(handle)) {
        return Out::Failure(ErrorCode::Destroyed);
    }

    return Out::Success(handle);
}

Result<PrefabSpawnResult> SpawnPrefab(PrefabWorld& prefabs, const AssetLease& lease,
                                      const SpawnPrefabParams& params,
                                      AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabSpawnResult>;
    ClearFailure(failure);
    if (auto checked = PrefabSpawnAccess::CheckParams(params); !checked) {
        return SpawnFail<PrefabSpawnResult>(failure, checked.Error(), lease.Asset());
    }

    auto archetype = PrefabSpawnAccess::ArchetypeOf(prefabs, lease, failure);
    if (!archetype) {
        return Out::Failure(archetype.Error());
    }

    if (auto same = PrefabSpawnAccess::CheckConfiguration(prefabs, *archetype.Value(), failure);
        !same) {
        return Out::Failure(same.Error());
    }

    Array<PrefabSpawnResult> results(prefabs.GetAllocator());
    const Span<const SpawnPrefabParams> one(&params, 1);
    AssetDiagnostic checked;
    if (auto prepared =
            PrefabSpawnAccess::PrepareResults(results.GetAllocator(), one, results, &checked);
        !prepared) {
        return SpawnFail<PrefabSpawnResult>(failure, prepared.Error(), lease.Asset(), checked.code);
    }

    usize done = 0;
    if (auto made =
            PrefabSpawnAccess::SpawnChunk(prefabs, archetype.Value(), &lease, one, results.View(),
                                          {}, nullptr, true, false, done, failure, nullptr);
        !made) {
        return Out::Failure(made.Error());
    }

    return Out::Success(Move(results[0]));
}

Result<SharedPtr<const PrefabArchetype>>
GetLeasedPrefabArchetype(PrefabWorld& prefabs, const AssetLease& lease,
                         AssetDiagnostic* failure) noexcept {
    using Out = Result<SharedPtr<const PrefabArchetype>>;
    ClearFailure(failure);
    auto archetype = PrefabSpawnAccess::ArchetypeOf(prefabs, lease, failure);
    if (!archetype) {
        return archetype;
    }

    if (auto same = PrefabSpawnAccess::CheckConfiguration(prefabs, *archetype.Value(), failure);
        !same) {
        return Out::Failure(same.Error());
    }

    return archetype;
}

Result<void> SpawnPrefabBatch(PrefabWorld& prefabs, const AssetLease& lease,
                              Span<const SpawnPrefabParams> params, Array<PrefabSpawnResult>& out,
                              AssetDiagnostic* failure) noexcept {
    ClearFailure(failure);
    out.Clear();
    AssetDiagnostic checked;
    if (auto prepared =
            PrefabSpawnAccess::PrepareResults(out.GetAllocator(), params, out, &checked);
        !prepared) {
        out.Clear();
        return SpawnFail<void>(failure, prepared.Error(), lease.Asset(), checked.code);
    }

    if (params.IsEmpty()) {
        return Result<void>::Success();
    }

    auto archetype = PrefabSpawnAccess::ArchetypeOf(prefabs, lease, failure);
    if (!archetype) {
        out.Clear();
        return Result<void>::Failure(archetype.Error());
    }

    if (auto same = PrefabSpawnAccess::CheckConfiguration(prefabs, *archetype.Value(), failure);
        !same) {
        out.Clear();
        return same;
    }

    return PrefabSpawnAccess::Batch(prefabs, archetype.Value(), &lease, params, out, failure);
}

Result<PrefabSpawnResult>
SpawnPrefabArchetype(PrefabWorld& prefabs, const SharedPtr<const PrefabArchetype>& archetype,
                     const SpawnPrefabParams& params, Span<ObjectHandle> nodes,
                     Array<PrefabSpawnedNode>* added, AssetDiagnostic* failure) noexcept {
    using Out = Result<PrefabSpawnResult>;
    ClearFailure(failure);
    if (added != nullptr) {
        added->Clear();
    }

    if (!archetype) {
        return SpawnFail<PrefabSpawnResult>(failure, ErrorCode::InvalidArgument, AssetId{});
    }

    const PrefabArchetype& value = *archetype;
    if (!nodes.IsEmpty() && nodes.Size() != value.NodeInfo().Size()) {
        return SpawnFail<PrefabSpawnResult>(failure, ErrorCode::InvalidArgument, value.Asset());
    }

    if (auto checked = PrefabSpawnAccess::CheckParams(params); !checked) {
        return SpawnFail<PrefabSpawnResult>(failure, checked.Error(), value.Asset());
    }

    if (auto same = PrefabSpawnAccess::CheckConfiguration(prefabs, value, failure); !same) {
        return Out::Failure(same.Error());
    }

    Array<PrefabSpawnResult> results(prefabs.GetAllocator());
    const Span<const SpawnPrefabParams> one(&params, 1);
    AssetDiagnostic checked;
    if (auto prepared = PrefabSpawnAccess::PrepareResults(results.GetAllocator(), one, results,
                                                          &checked, value.LayeredNested());
        !prepared) {
        return SpawnFail<PrefabSpawnResult>(failure, prepared.Error(), value.Asset(), checked.code);
    }

    usize done = 0;
    if (auto made =
            PrefabSpawnAccess::SpawnChunk(prefabs, archetype, nullptr, one, results.View(), nodes,
                                          added, true, false, done, failure, nullptr);
        !made) {
        return Out::Failure(made.Error());
    }

    return Out::Success(Move(results[0]));
}

Result<PrefabSpawnResult> PlacePrefabArchetype(PrefabWorld& prefabs,
                                               const SharedPtr<const PrefabArchetype>& archetype,
                                               ObjectHandle level, Span<ObjectHandle> nodes,
                                               AssetDiagnostic* failure,
                                               const PrefabPlaceOptions* options) noexcept {
    using Out = Result<PrefabSpawnResult>;
    ClearFailure(failure);
    const PrefabPlaceOptions none;
    const PrefabPlaceOptions& given = options != nullptr ? *options : none;
    if (given.added != nullptr) {
        given.added->Clear();
    }

    if (!archetype) {
        return SpawnFail<PrefabSpawnResult>(failure, ErrorCode::InvalidArgument, AssetId{});
    }

    const PrefabArchetype& value = *archetype;
    if (!nodes.IsEmpty() && nodes.Size() != value.NodeInfo().Size()) {
        return SpawnFail<PrefabSpawnResult>(failure, ErrorCode::InvalidArgument, value.Asset());
    }

    // 편집 World·편집기 구성만 연다(Cooked 해석은 EditorOnly 필드를 빼서 다시 저장하면 잃는다).
    // 해석 전에 거부한다(만든 뒤 편입이 거부하면 비용과 GC 쓰레기만 남는다).
    if (prefabs.GetWorld().Kind() != WorldKind::Editor ||
        prefabs.Configuration() != ClassDefaultsConfiguration::Editor) {
        return SpawnFail<PrefabSpawnResult>(failure, ErrorCode::Unsupported, value.Asset());
    }

    if (auto same = PrefabSpawnAccess::CheckConfiguration(prefabs, value, failure); !same) {
        return Out::Failure(same.Error());
    }

    // 층 원형은 추적 spawn만 받는다(15.29.15절 — 편집 열기는 구성 칸 없는 본문만 놓고, Apply의
    // 새 중첩 배치는 열기가 따로 추적 spawn한다).
    if (!value.LayeredNested().IsEmpty()) {
        Log::Error(LogPrefabSpawn,
                   "Prefab {Prefab} layered archetype can only be spawned as a tracked instance",
                   value.Asset().value);
        return SpawnFail<PrefabSpawnResult>(failure, ErrorCode::InvalidArgument, value.Asset(),
                                            AssetDiagnosticCode::PrefabOverridePathInvalid);
    }

    // 편집 열기는 인스턴스 Guid가 없다(Entity ID = 저장 값 entityGuid).
    SpawnPrefabParams params;
    params.level = level;
    params.overrides = given.overrides;
    params.issues = given.issues;
    // 집합 모양 검사는 spawn과 같다(NestedInstance는 계획이 거부한다 — 층 원형이 아니다).
    {
        HashSet<uptr> seen(prefabs.GetAllocator());
        AssetDiagnostic checked;
        if (auto valid = PrefabSpawnAccess::CheckOverrides(prefabs.GetAllocator(), params, {}, seen,
                                                           &checked);
            !valid) {
            return SpawnFail<PrefabSpawnResult>(failure, valid.Error(), value.Asset(),
                                                checked.code);
        }
    }

    Array<PrefabSpawnResult> results(prefabs.GetAllocator());
    if (!results.TryEmplaceBack(prefabs.GetAllocator())) {
        return SpawnFail<PrefabSpawnResult>(failure, ErrorCode::OutOfMemory, value.Asset());
    }

    usize done = 0;
    const Span<const SpawnPrefabParams> one(&params, 1);
    if (auto made =
            PrefabSpawnAccess::SpawnChunk(prefabs, archetype, nullptr, one, results.View(), nodes,
                                          given.added, true, true, done, failure, &given);
        !made) {
        return Out::Failure(made.Error());
    }

    return Out::Success(Move(results[0]));
}

} // namespace rocks
