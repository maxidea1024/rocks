#include "PrefabArchetypeFinish.h"
#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <ObjectSerialization/ObjectRecord.h>
#include <Platform/Fatal.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <Prefab/PrefabPlacement.generated.h>
#include <Prefab/PrefabSpawn.h>
#include <World/EntityRemap.h>
#include <WorldBody/WorldBody.h>

// 해석된 프리팹 원형이다(Docs/Design/Prefab/08-Pf2ArchetypeData.ko.md 11.5절 PF2d).
namespace rocks {

namespace {

constexpr LogCategory LogPrefabArchetype{"Prefab"};

template <class T>
Result<T> ArchetypeFail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                        AssetId asset) noexcept {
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
Result<T> ArchetypeForward(AssetDiagnostic* failure, ErrorCode error, AssetId asset) noexcept {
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

} // namespace

PrefabArchetype::PrefabArchetype(Allocator& allocator) noexcept
    : graphs_(allocator), nodeInfo_(allocator), nodePaths_(allocator), nodeEntities_(allocator),
      nodeKeys_(allocator), nodeTypes_(allocator), paths_(allocator), nodeIndex_(allocator),
      aliases_(allocator), aliasIndex_(allocator), aliasNext_(allocator), pathAliases_(allocator),
      pathAliasIndex_(allocator), pathAliasNext_(allocator), pathAliasTargetIndex_(allocator),
      pathAliasTargetNext_(allocator), pathAliasHeads_(allocator), roots_(allocator),
      nodeRoots_(allocator), rootComponents_(allocator), rootComponentStarts_(allocator),
      issues_(allocator), layered_(allocator), leases_(allocator), types_(allocator),
      replacedRoots_(allocator) {
}

bool PrefabArchetype::ChangedDefaults() const noexcept {
    for (const PrefabArchetypeGraph& graph : graphs_) {
        if (!graph.judged.changedDefaults.IsEmpty()) {
            return true;
        }
    }

    return layerChangedDefaults_;
}

Guid PrefabArchetype::NodeEntity(uint32 node) const noexcept {
    if (node >= nodeEntities_.Size()) {
        platform::Fatal("PrefabArchetype::NodeEntity node out of range");
    }

    return nodeEntities_[node];
}

PrefabArchetypeNodeType PrefabArchetype::NodeType(uint32 node) const noexcept {
    if (node >= nodeTypes_.Size()) {
        platform::Fatal("PrefabArchetype::NodeType node out of range");
    }

    return nodeTypes_[node];
}

Guid PrefabArchetype::NodeKey(uint32 node) const noexcept {
    if (node >= nodeKeys_.Size()) {
        platform::Fatal("PrefabArchetype::NodeKey node out of range");
    }

    return nodeKeys_[node];
}

Guid PrefabArchetype::AddressEntity(Span<const Guid> path, const Guid& node) const noexcept {
    if (auto found = FindNode(path, node); found) {
        return nodeEntities_[found.Value()];
    }

    if (!framed_) {
        return DerivePrefabAddressEntity(path, node);
    }

    // 가장 긴 접두부터 경로 행을 찾는다(빈 경로 0번 행은 늘 있다 — 고아 계산만 쓰는 느린 길).
    for (usize length = path.Size(); length > 0; --length) {
        const Span<const Guid> head = path.Slice(0, length);
        for (const PrefabArchetypePath& row : paths_) {
            if (!SamePrefabInstancePath(row.path.View(), head)) {
                continue;
            }

            const Span<const Guid> entityHead =
                row.entityPath.IsEmpty() ? row.path.View() : row.entityPath.View();
            const Guid rest =
                DerivePrefabAddressEntity(path.Slice(length, path.Size() - length), node);
            return DerivePrefabAddressEntity(entityHead, rest);
        }
    }

    return DerivePrefabAddressEntity(path, node);
}

uint32 PrefabArchetype::RootAnchorPath(uint32 root) const noexcept {
    if (root >= roots_.Size()) {
        platform::Fatal("PrefabArchetype::RootAnchorPath root out of range");
    }

    return nodePaths_[roots_[root]];
}

Result<uint32> PrefabArchetype::FindNode(const Guid& node) const noexcept {
    return FindNode(Span<const Guid>{}, node);
}

Result<uint32> PrefabArchetype::FindNode(const PrefabNodeAddress& address) const noexcept {
    return FindNode(address.instancePath.View(), address.node);
}

Result<uint32> PrefabArchetype::FindNode(Span<const Guid> path, const Guid& node) const noexcept {
    if (path.Size() > MaxPrefabNestingDepth) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    // 접두 별칭은 경로를 늘 줄이므로 바꾼 경로는 지역 버퍼에 들어간다(16.33.12절 — 할당 없음).
    Guid buffer[MaxPrefabNestingDepth];
    Span<const Guid> current = path;
    for (;;) {
        if (auto found = FindNodeDirect(current, node); found) {
            return found;
        }

        const PrefabArchetypePathAlias* alias = FindPathAlias(current);
        if (alias == nullptr) {
            return Result<uint32>::Failure(ErrorCode::NotFound);
        }

        // 대상이 from보다 짧아 앞에서부터 덮어써도 아직 읽을 칸(from 뒤)을 지우지 않는다.
        const Span<const Guid> to = alias->to.View();
        const usize rest = current.Size() - alias->from.Size();
        for (usize step = 0; step < to.Size(); ++step) {
            buffer[step] = to[step];
        }

        for (usize step = 0; step < rest; ++step) {
            buffer[to.Size() + step] = current[alias->from.Size() + step];
        }

        current = Span<const Guid>(buffer, to.Size() + rest);
    }
}

const PrefabArchetypePathAlias*
PrefabArchetype::FindPathAlias(Span<const Guid> path) const noexcept {
    if (pathAliases_.IsEmpty() || path.Size() < 2 || !pathAliasHeads_.Contains(path[0])) {
        return nullptr;
    }

    for (usize length = path.Size() < pathAliasLongest_ ? path.Size() : pathAliasLongest_;
         length >= 2; --length) {
        const Span<const Guid> prefix(path.Data(), length);
        const uint32* first = pathAliasIndex_.Find(DerivePrefabAddressEntity(prefix, Guid{}));
        for (uint32 at = first != nullptr ? *first : AliasChainEnd; at != AliasChainEnd;
             at = pathAliasNext_[at]) {
            if (SamePrefabInstancePath(pathAliases_[at].from.View(), prefix)) {
                return &pathAliases_[at];
            }
        }
    }

    return nullptr;
}

uint32 PrefabArchetype::FirstPathAliasTo(Span<const Guid> to) const noexcept {
    if (pathAliasTargetIndex_.IsEmpty() || to.IsEmpty()) {
        return AliasChainEnd;
    }

    const uint32* first = pathAliasTargetIndex_.Find(DerivePrefabAddressEntity(to, Guid{}));
    uint32 at = first != nullptr ? *first : AliasChainEnd;
    while (at != AliasChainEnd && !SamePrefabInstancePath(pathAliases_[at].to.View(), to)) {
        at = pathAliasTargetNext_[at];
    }

    return at;
}

uint32 PrefabArchetype::NextPathAliasTo(uint32 alias) const noexcept {
    if (alias >= pathAliases_.Size()) {
        platform::Fatal("PrefabArchetype::NextPathAliasTo alias out of range");
    }

    const Span<const Guid> to = pathAliases_[alias].to.View();
    uint32 at = pathAliasTargetNext_[alias];
    while (at != AliasChainEnd && !SamePrefabInstancePath(pathAliases_[at].to.View(), to)) {
        at = pathAliasTargetNext_[at];
    }

    return at;
}

Result<uint32> PrefabArchetype::FindNodeDirect(Span<const Guid> path,
                                               const Guid& node) const noexcept {

    // 색인은 주소 Entity 키다 — 찾은 노드의 경로·NodeGuid가 정말 같은지 본다(다른 주소의 파생
    // 값이 우연히 같아도 그 주소로 답하지 않는다).
    const Guid key = DerivePrefabAddressEntity(path, node);
    const uint32* index = nodeIndex_.Find(key);
    if (index != nullptr && nodeInfo_[*index].node == node &&
        SamePrefabInstancePath(paths_[nodePaths_[*index]].path.View(), path)) {
        return Result<uint32>::Success(*index);
    }

    // 정상 주소가 없으면 별칭이다(빈 경로는 보지 않는다 — 16.32.6절 U14). 같은 열쇠 사슬에서
    // from이 요청과 같은 별칭만 답한다.
    if (path.IsEmpty() || aliasIndex_.IsEmpty()) {
        return Result<uint32>::Failure(ErrorCode::NotFound);
    }

    const uint32* first = aliasIndex_.Find(key);
    for (uint32 at = first != nullptr ? *first : AliasChainEnd; at != AliasChainEnd;
         at = aliasNext_[at]) {
        const PrefabArchetypeAlias& row = aliases_[at];
        if (row.from.node == node && SamePrefabInstancePath(row.from.instancePath.View(), path)) {
            return Result<uint32>::Success(row.node);
        }
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

Result<void> PrefabArchetype::NodeAddress(uint32 node, PrefabNodeAddress& out) const noexcept {
    if (node >= nodeInfo_.Size()) {
        platform::Fatal("PrefabArchetype::NodeAddress node out of range");
    }

    out.instancePath.Clear();
    if (!out.instancePath.TryAppend(paths_[nodePaths_[node]].path.View())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.node = nodeInfo_[node].node;
    return Result<void>::Success();
}

namespace detail {

// FinishPrefabArchetype이 원형의 비공개 칸을 채우는 문이다.
struct PrefabArchetypeAccess {
    static Result<SharedPtr<const PrefabArchetype>>
    Finish(Allocator& allocator, TypeRegistry& types, PrefabArchetypeParts&& parts,
           Span<const GraphNodeTableEntry> table, AssetDiagnostic* failure) noexcept;
};

} // namespace detail

namespace {

// 쿠킹 입력의 경로 행·노드 경로 번호·별칭을 원형 부품으로 옮긴다(16.37.2절 C3 — 모양은 Finish가
// 본다). 오류: 할당 실패.
Result<void> FillCookedArchetypeParts(PrefabArchetypeInput& input,
                                      PrefabArchetypeParts& parts) noexcept {
    Allocator& allocator = parts.paths.GetAllocator();
    if (!parts.paths.TryReserve(input.cookedPaths.Size()) ||
        !parts.nodePaths.TryAppend(input.cookedNodePaths.View()) ||
        !parts.aliases.TryReserve(input.cookedAliases.Size()) ||
        !parts.pathAliases.TryReserve(input.cookedPathAliases.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (PrefabCookedPath& cooked : input.cookedPaths) {
        PrefabArchetypePath row(allocator);
        row.path = Move(cooked.path);
        row.entityPath = Move(cooked.entityPath);
        row.transforms = Move(cooked.transforms);
        row.prefab = cooked.prefab;
        (void)parts.paths.TryPushBack(Move(row));
    }

    for (PrefabCookedAlias& cooked : input.cookedAliases) {
        PrefabArchetypePartAlias alias(allocator);
        alias.from = Move(cooked.from);
        alias.to = Move(cooked.to);
        (void)parts.aliases.TryPushBack(Move(alias));
    }

    for (PrefabCookedPathAlias& cooked : input.cookedPathAliases) {
        PrefabArchetypePartPathAlias alias(allocator);
        alias.from = Move(cooked.from);
        alias.to = Move(cooked.to);
        (void)parts.pathAliases.TryPushBack(Move(alias));
    }

    parts.pathAliasRowsRequired = true;
    return Result<void>::Success();
}

// 저장 본문(그래프 하나 — 노드 0개면 그래프가 없다, Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md
// 16.38.1절 E1)을 표 판정·NodeTable·노드 정보 대조와 함께 원형 그래프로 만든다. table은 빈 채로
// 받는다. 오류는 ResolvePrefabArchetype 1–2단계와 같다.
Result<void> BuildBodyArchetypeGraph(Allocator& allocator, TypeRegistry& types,
                                     ClassDefaultsConfiguration configuration,
                                     PrefabArchetypeInput& input,
                                     Array<PrefabArchetypeGraph>& graphs,
                                     Array<GraphNodeTableEntry>& table,
                                     AssetDiagnostic* failure) noexcept {
    // 1. 표 판정(11.2절 — 해석된 원형은 spawn용이라 읽기 전용 열기가 없다).
    const AssetId asset = input.asset;
    WorldBodyTableCheck check(allocator);
    {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyTableOptions options;
        options.configuration = configuration;
        options.label = "Prefab body";
        options.diagnostic = &code;
        if (auto judged = CheckWorldBodyTables(
                allocator, types,
                WorldBodyTables{input.bodyTypes.View(), input.bodySubobjects.View()}, options,
                check);
            !judged) {
            return ArchetypeFail<void>(failure, code, judged.Error(), asset);
        }
    }

    // 2. NodeTable과 objectCount, 노드 정보. 빈 본문(노드 0 — graph는 노드 0개를 담지 못해 byte가
    // 없다, 16.29.12절)은 노드 0 원형이 된다: 놓기 override가 최상위 Actor를 더할 때만 놓인다.
    if (input.body.IsEmpty()) {
        if (input.objectCount != 0 || !input.nodeInfo.IsEmpty() || !input.bodyTypes.IsEmpty() ||
            !input.bodySubobjects.IsEmpty()) {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} body is empty but its object count is {Count} and it has "
                       "{Nodes} node info rows, {Types} body types and {Subobjects} body "
                       "subobjects",
                       asset.value, input.objectCount, input.nodeInfo.Size(),
                       input.bodyTypes.Size(), input.bodySubobjects.Size());
            return ArchetypeFail<void>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                       ErrorCode::CorruptData, asset);
        }
    } else if (auto read =
                   ReadGraphNodeTable(allocator, input.body.View(), MakePrefabGraphLimits(), table);
               !read) {
        // 읽기 오류 코드는 그대로 둔다(ValidatePrefabNodeInfo와 같은 규칙 — 형식 Unsupported·한도
        // CapacityExceeded·손상 CorruptData).
        if (read.Error() != ErrorCode::OutOfMemory) {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} body node table could not be read: {Error}", asset.value,
                       ErrorCodeName(read.Error()));
        }

        return ArchetypeFail<void>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                   read.Error(), asset);
    }

    if (table.Size() != input.objectCount) {
        Log::Error(LogPrefabArchetype,
                   "Prefab {Prefab} body has {Nodes} nodes but its object count is {Count}",
                   asset.value, table.Size(), input.objectCount);
        return ArchetypeFail<void>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                   ErrorCode::CorruptData, asset);
    }

    if (!input.body.IsEmpty()) {
        // 쿠킹 본문은 같은 프리팹 두 중첩이 NodeGuid를 함께 쓴다(주소 겹침은 마무리가 본다).
        AssetDiagnostic checkedFailure;
        if (auto checked =
                ValidatePrefabNodeInfo(allocator, input.body.View(), input.nodeInfo.View(),
                                       &checkedFailure, PrefabNodeGuidScope::Body);
            !checked) {
            if (checked.Error() != ErrorCode::OutOfMemory) {
                Log::Error(LogPrefabArchetype,
                           "Prefab {Prefab} node info does not match its body: {Error} "
                           "(diagnostic {Code})",
                           asset.value, ErrorCodeName(checked.Error()),
                           static_cast<uint32>(checkedFailure.code));
            }

            if (failure != nullptr) {
                *failure = checkedFailure;
            }

            return ArchetypeForward<void>(failure, checked.Error(), asset);
        }
    }

    // 원형이 만든 노드(종류 0)의 타입은 본문 타입 표에 있어야 한다(표 판정과 타입 lease가 그 타입을
    // 덮는다 — 없으면 spawn마다 해석이 실패한다).
    for (const GraphNodeTableEntry& node : table) {
        if (node.kind != GraphNodeKindObject) {
            continue;
        }

        bool listed = false;
        for (const WorldBodyType& row : input.bodyTypes) {
            listed = listed || row.type == node.type;
        }

        if (!listed) {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} body has a node of a type missing from its body types",
                       asset.value);
            return ArchetypeFail<void>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                       ErrorCode::CorruptData, asset);
        }
    }

    // 사라진 선언 부분은 해석 전에 정리한다. 남아 있으면 그 노드가 spawn과 수집까지 간다.
    if (!check.vanished.IsEmpty()) {
        Log::Error(LogPrefabArchetype,
                   "Prefab {Prefab} body still has class subobjects its classes no longer declare; "
                   "call RefreshVanishedPrefabInput before resolving it",
                   asset.value);
        return ArchetypeFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                   asset);
    }

    // table의 record는 본문 byte를 가리키며 Move는 그 버퍼를 그대로 옮긴다.
    if (!input.body.IsEmpty()) {
        PrefabArchetypeGraph graph(allocator);
        graph.body = Move(input.body);
        graph.nodeCount = static_cast<uint32>(table.Size());
        graph.types = Move(input.bodyTypes);
        graph.subobjects = Move(input.bodySubobjects);
        graph.judged = Move(check);
        if (!graphs.TryPushBack(Move(graph))) {
            return ArchetypeFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                       asset);
        }
    }

    return Result<void>::Success();
}

bool SameGraphTypeRow(const WorldBodyType& left, const WorldBodyType& right) noexcept {
    return left.type == right.type && left.schemaVersion == right.schemaVersion &&
           left.classDefaults == right.classDefaults;
}

bool SameGraphSubobjectRow(const WorldBodySubobject& left,
                           const WorldBodySubobject& right) noexcept {
    return left.owner == right.owner && left.subobject == right.subobject &&
           left.defaults == right.defaults;
}

// 쿠킹 입력의 본문 그래프 목록(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E6)을 원형
// 그래프로 나누고 검사한다: 그래프 수·크기 한도, byte·노드 합, 그래프 표 합집합 = asset 표,
// 그래프마다 표 판정·import 수 = 외부 참조 수·NodeTable·노드 정보(주소 범위 NodeGuid)·종류 0 노드
// 타입이 그 그래프 표에 있음. import 범위·자기 그래프는 원형 마무리가 본다(계약 위반 → 손상). 노드
// 0 쿠킹 원형은 목록과 본문이 모두 빈다. 손상은
// CorruptData(CorruptPackage·PrefabNodeTableMismatch)와 Error 로그다.
Result<void> BuildCookedArchetypeGraphs(Allocator& allocator, TypeRegistry& types,
                                        ClassDefaultsConfiguration configuration,
                                        PrefabArchetypeInput& input,
                                        Array<PrefabArchetypeGraph>& graphs,
                                        Array<GraphNodeTableEntry>& table,
                                        AssetDiagnostic* failure) noexcept {
    const AssetId asset = input.asset;
    auto corrupt = [&](AssetDiagnosticCode code, const char* what) noexcept {
        Log::Error(LogPrefabArchetype, "Prefab {Prefab} cooked body graphs are malformed: {What}",
                   asset.value, what);
        return ArchetypeFail<void>(failure, code, ErrorCode::CorruptData, asset);
    };
    auto outOfMemory = [&]() noexcept {
        return ArchetypeFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                   asset);
    };
    const Span<const PrefabCookedGraph> cookedGraphs = input.cookedGraphs.View();
    if (cookedGraphs.IsEmpty()) {
        if (!input.body.IsEmpty() || input.objectCount != 0 || !input.nodeInfo.IsEmpty() ||
            !input.bodyTypes.IsEmpty() || !input.bodySubobjects.IsEmpty()) {
            return corrupt(AssetDiagnosticCode::PrefabNodeTableMismatch,
                           "a cooked body with nodes has no graph list (recook the prefab)");
        }

        return Result<void>::Success();
    }

    if (cookedGraphs.Size() > MaxPrefabGraphs) {
        return corrupt(AssetDiagnosticCode::CorruptPackage,
                       "there are more graphs than MaxPrefabGraphs");
    }

    uint64 byteTotal = 0;
    uint64 nodeTotal = 0;
    for (const PrefabCookedGraph& graph : cookedGraphs) {
        if (graph.nodeCount == 0 || graph.nodeCount > MaxPrefabNodes || graph.byteCount == 0 ||
            graph.byteCount > MaxPrefabBodyBytes) {
            return corrupt(AssetDiagnosticCode::CorruptPackage,
                           "a graph is empty or larger than its limit");
        }

        byteTotal += graph.byteCount;
        nodeTotal += graph.nodeCount;
    }

    if (byteTotal != input.body.Size()) {
        return corrupt(AssetDiagnosticCode::CorruptPackage,
                       "the graph byte counts do not add up to the body");
    }

    if (nodeTotal != input.objectCount || nodeTotal != input.nodeInfo.Size()) {
        return corrupt(AssetDiagnosticCode::PrefabNodeTableMismatch,
                       "the graph node counts do not add up to the object count and node info");
    }

    // asset 표는 그래프 표의 합집합이다(유도 키·타입 닫힘·지문 행이 asset 표를 읽는다).
    {
        Array<WorldBodyType> unionTypes(allocator);
        Array<WorldBodySubobject> unionSubobjects(allocator);
        for (const PrefabCookedGraph& graph : cookedGraphs) {
            auto mergedTypes = MergePrefabGraphTypes(graph.types.View(), unionTypes);
            auto mergedSubobjects =
                mergedTypes ? MergePrefabGraphSubobjects(graph.subobjects.View(), unionSubobjects)
                            : Result<void>::Failure(mergedTypes.Error());
            if (!mergedSubobjects) {
                if (mergedSubobjects.Error() == ErrorCode::OutOfMemory) {
                    return outOfMemory();
                }

                return corrupt(AssetDiagnosticCode::CorruptPackage,
                               "a graph table is not sorted or disagrees with another graph");
            }
        }

        bool same = unionTypes.Size() == input.bodyTypes.Size() &&
                    unionSubobjects.Size() == input.bodySubobjects.Size();
        for (usize index = 0; same && index < unionTypes.Size(); ++index) {
            same = SameGraphTypeRow(unionTypes[index], input.bodyTypes[index]);
        }

        for (usize index = 0; same && index < unionSubobjects.Size(); ++index) {
            same = SameGraphSubobjectRow(unionSubobjects[index], input.bodySubobjects[index]);
        }

        if (!same) {
            return corrupt(AssetDiagnosticCode::CorruptPackage,
                           "the body tables are not the union of the graph tables");
        }
    }

    if (!graphs.TryReserve(cookedGraphs.Size()) || !table.TryReserve(input.objectCount)) {
        return outOfMemory();
    }

    const bool single = cookedGraphs.Size() == 1;
    usize offset = 0;
    uint32 first = 0;
    for (PrefabCookedGraph& cookedGraph : input.cookedGraphs) {
        PrefabArchetypeGraph graph(allocator);
        // table의 record는 그래프 byte를 가리키며 Move는 그 버퍼를 그대로 옮긴다.
        if (single) {
            graph.body = Move(input.body);
        } else if (!graph.body.TryAppend(input.body.View().Slice(offset, cookedGraph.byteCount))) {
            return outOfMemory();
        }

        offset += cookedGraph.byteCount;
        graph.firstNode = first;
        graph.nodeCount = cookedGraph.nodeCount;
        graph.types = Move(cookedGraph.types);
        graph.subobjects = Move(cookedGraph.subobjects);
        graph.imports = Move(cookedGraph.imports);
        {
            AssetDiagnosticCode code = AssetDiagnosticCode::None;
            WorldBodyTableOptions options;
            options.configuration = configuration;
            options.label = "Prefab body";
            options.diagnostic = &code;
            if (auto judged = CheckWorldBodyTables(
                    allocator, types, WorldBodyTables{graph.types.View(), graph.subobjects.View()},
                    options, graph.judged);
                !judged) {
                return ArchetypeFail<void>(failure, code, judged.Error(), asset);
            }
        }

        // import 표 길이는 그래프 byte의 외부 참조 수다(30장 16.38.1절 E9 W5).
        auto externals =
            ReadGraphExternalCount(allocator, graph.body.View(), MakePrefabGraphLimits());
        if (!externals) {
            if (externals.Error() != ErrorCode::OutOfMemory) {
                Log::Error(LogPrefabArchetype,
                           "Prefab {Prefab} cooked graph at node {First} could not be read: "
                           "{Error}",
                           asset.value, first, ErrorCodeName(externals.Error()));
                return ArchetypeFail<void>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                           ErrorCode::CorruptData, asset);
            }

            return outOfMemory();
        }

        if (externals.Value() != graph.imports.Size()) {
            return corrupt(AssetDiagnosticCode::CorruptPackage,
                           "a graph import list does not match its external reference count");
        }

        const usize before = table.Size();
        if (auto read = AppendPrefabGraphNodeTable(allocator, graph, table); !read) {
            if (read.Error() != ErrorCode::OutOfMemory) {
                Log::Error(LogPrefabArchetype,
                           "Prefab {Prefab} cooked graph at node {First} node table could not be "
                           "read: {Error}",
                           asset.value, first, ErrorCodeName(read.Error()));
                return ArchetypeFail<void>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                           ErrorCode::CorruptData, asset);
            }

            return outOfMemory();
        }

        // 쿠킹 본문은 같은 프리팹 두 중첩이 NodeGuid를 함께 쓴다(주소 겹침은 마무리가 본다).
        AssetDiagnostic checkedFailure;
        if (auto checked = ValidatePrefabNodeInfo(
                allocator, graph.body.View(), input.nodeInfo.View().Slice(first, graph.nodeCount),
                &checkedFailure, PrefabNodeGuidScope::Address);
            !checked) {
            if (checked.Error() != ErrorCode::OutOfMemory) {
                Log::Error(LogPrefabArchetype,
                           "Prefab {Prefab} node info does not match its cooked graph at node "
                           "{First}: {Error} (diagnostic {Code})",
                           asset.value, first, ErrorCodeName(checked.Error()),
                           static_cast<uint32>(checkedFailure.code));
            }

            if (failure != nullptr) {
                *failure = checkedFailure;
            }

            return ArchetypeForward<void>(failure, checked.Error(), asset);
        }

        // 원형이 만든 노드(종류 0)의 타입은 그 그래프 표에 있어야 한다(그래프마다 표 판정·타입
        // lease가 그 타입을 덮는다).
        for (usize node = before; node < table.Size(); ++node) {
            if (table[node].kind != GraphNodeKindObject) {
                continue;
            }

            bool listed = false;
            for (const WorldBodyType& row : graph.types) {
                listed = listed || row.type == table[node].type;
            }

            if (!listed) {
                return corrupt(AssetDiagnosticCode::PrefabNodeTableMismatch,
                               "a graph has a node of a type missing from its graph types");
            }
        }

        first += graph.nodeCount;
        (void)graphs.TryPushBack(Move(graph));
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CopyPrefabArchetypeInput(const Package& package, const PrefabAsset& asset, AssetId id,
                                      const ContentHash& resolvedRevision,
                                      PrefabArchetypeInput& out,
                                      AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    // 패키지 종류와 쿠킹 칸이 맞아야 한다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C2 — 쿠킹
    // 패키지는 펼친 원형만, 편집기 패키지는 구성 원천만 담는다).
    const bool cooked = !(asset.cookedRevision == ContentHash{});
    if (cooked != (package.Kind() == PackageKind::Cooked)) {
        if (cooked) {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} is an editor package with cooked archetype fields",
                       id.value);
        } else {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} is a cooked package without cooked archetype fields",
                       id.value);
        }

        return ArchetypeFail<void>(failure, AssetDiagnosticCode::CorruptPackage,
                                   ErrorCode::CorruptData, id);
    }

    // 본문 없는 prefab(variant·중첩만 — 노드 0)은 bulk가 없다(15.3절). 노드가 있는데 참조가 비면
    // BulkBytes가 거부한다(InvalidArgument).
    Span<const uint8> body;
    if (asset.objectCount != 0 || !asset.body.IsEmpty()) {
        auto bytes = package.BulkBytes(asset.body, failure);
        if (!bytes) {
            return ArchetypeForward<void>(failure, bytes.Error(), id);
        }

        body = bytes.Value();
    }

    out.body.Clear();
    out.nodeInfo.Clear();
    out.bodyTypes.Clear();
    out.bodySubobjects.Clear();
    out.nested.Clear();
    out.crossReferences.Clear();
    out.aliases.Clear();
    out.pathAliases.Clear();
    out.cookedPaths.Clear();
    out.cookedNodePaths.Clear();
    out.cookedAliases.Clear();
    out.cookedPathAliases.Clear();
    out.cookedGraphs.Clear();
    Allocator& allocator = out.nested.GetAllocator();
    bool copied = out.body.TryAppend(body) && out.nodeInfo.TryAppend(asset.nodeInfo.View()) &&
                  out.bodyTypes.TryAppend(asset.bodyTypes.View()) &&
                  out.bodySubobjects.TryAppend(asset.bodySubobjects.View()) &&
                  CopyPrefabOverrideSet(asset.overrides, out.overrides) &&
                  out.nested.TryReserve(asset.nested.Size()) &&
                  out.crossReferences.TryReserve(asset.crossReferences.Size()) &&
                  out.aliases.TryReserve(asset.aliases.Size()) &&
                  out.pathAliases.TryReserve(asset.pathAliases.Size()) &&
                  out.cookedPaths.TryReserve(asset.cookedPaths.Size()) &&
                  out.cookedNodePaths.TryAppend(asset.cookedNodePaths.View()) &&
                  out.cookedAliases.TryReserve(asset.cookedAliases.Size()) &&
                  out.cookedPathAliases.TryReserve(asset.cookedPathAliases.Size()) &&
                  out.cookedGraphs.TryReserve(asset.cookedGraphs.Size());
    for (usize index = 0; copied && index < asset.nested.Size(); ++index) {
        PrefabPlacement placement(allocator);
        copied =
            GeneratedType<PrefabPlacement>::CopyValue(placement, asset.nested[index], allocator) &&
            out.nested.TryPushBack(Move(placement));
    }

    for (usize index = 0; copied && index < asset.crossReferences.Size(); ++index) {
        PrefabCrossReference row(allocator);
        copied = GeneratedType<PrefabCrossReference>::CopyValue(row, asset.crossReferences[index],
                                                                allocator) &&
                 out.crossReferences.TryPushBack(Move(row));
    }

    for (usize index = 0; copied && index < asset.aliases.Size(); ++index) {
        PrefabNodeAlias alias(allocator);
        copied =
            GeneratedType<PrefabNodeAlias>::CopyValue(alias, asset.aliases[index], allocator) &&
            out.aliases.TryPushBack(Move(alias));
    }

    for (usize index = 0; copied && index < asset.pathAliases.Size(); ++index) {
        PrefabPathAlias alias(allocator);
        copied =
            GeneratedType<PrefabPathAlias>::CopyValue(alias, asset.pathAliases[index], allocator) &&
            out.pathAliases.TryPushBack(Move(alias));
    }

    for (usize index = 0; copied && index < asset.cookedPaths.Size(); ++index) {
        PrefabCookedPath row(allocator);
        copied =
            GeneratedType<PrefabCookedPath>::CopyValue(row, asset.cookedPaths[index], allocator) &&
            out.cookedPaths.TryPushBack(Move(row));
    }

    for (usize index = 0; copied && index < asset.cookedAliases.Size(); ++index) {
        PrefabCookedAlias alias(allocator);
        copied = GeneratedType<PrefabCookedAlias>::CopyValue(alias, asset.cookedAliases[index],
                                                             allocator) &&
                 out.cookedAliases.TryPushBack(Move(alias));
    }

    for (usize index = 0; copied && index < asset.cookedPathAliases.Size(); ++index) {
        PrefabCookedPathAlias alias(allocator);
        copied = GeneratedType<PrefabCookedPathAlias>::CopyValue(
                     alias, asset.cookedPathAliases[index], allocator) &&
                 out.cookedPathAliases.TryPushBack(Move(alias));
    }

    for (usize index = 0; copied && index < asset.cookedGraphs.Size(); ++index) {
        PrefabCookedGraph graph(allocator);
        copied = GeneratedType<PrefabCookedGraph>::CopyValue(graph, asset.cookedGraphs[index],
                                                             allocator) &&
                 out.cookedGraphs.TryPushBack(Move(graph));
    }

    if (!copied) {
        return ArchetypeFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory, id);
    }

    out.base = asset.base.asset;
    out.cookedRevision = asset.cookedRevision;

    out.asset = id;
    out.contentRevision = asset.contentRevision;
    out.resolvedRevision = resolvedRevision;
    out.objectCount = asset.objectCount;
    return Result<void>::Success();
}

Result<SharedPtr<const PrefabArchetype>>
ResolvePrefabArchetype(Allocator& allocator, TypeRegistry& types,
                       ClassDefaultsConfiguration configuration, PrefabArchetypeInput&& input,
                       AssetDiagnostic* failure) noexcept {
    using Out = SharedPtr<const PrefabArchetype>;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    const AssetId asset = input.asset;
    // 0. 구성 칸 있는 입력은 펼치기(ResolvePrefabResolveInput)가 맡는다 — 구성 칸을 버리고 본문만
    // 해석하지 않는다(계약 위반, 15.26절).
    if (HasPrefabComposition(input)) {
        Log::Error(LogPrefabArchetype,
                   "Prefab {Prefab} archetype input is a variant or holds nested prefabs; expand "
                   "it with ResolvePrefabResolveInput",
                   asset.value);
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                  asset);
    }

    // 쿠킹 입력은 Cooked 구성에서만 받는다(Docs/Design/Prefab/29-Pf8Cook.ko.md 16.37.2절 C2·C3 —
    // 쿠킹 본문은 Cooked 지문이고 EditorOnly 노드가 빠졌다).
    const bool cooked = IsCookedPrefabInput(input);
    if (cooked) {
        if (configuration != ClassDefaultsConfiguration::Cooked) {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} archetype input is a cooked archetype; it resolves only in "
                       "the cooked configuration",
                       asset.value);
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None,
                                      ErrorCode::InvalidArgument, asset);
        }

        if (!input.aliases.IsEmpty() || !input.pathAliases.IsEmpty()) {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} is a cooked archetype that still holds editor aliases",
                       asset.value);
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::CorruptPackage,
                                      ErrorCode::CorruptData, asset);
        }

        if (auto checked = CheckPrefabCookedAliases(asset, input.cookedAliases.View(),
                                                    input.cookedPathAliases.View(), failure);
            !checked) {
            return Result<Out>::Failure(checked.Error());
        }
    }

    // 1–2. 본문 그래프·표 판정·NodeTable·노드 정보. 쿠킹 입력은 부분 그래프 목록이고(Docs/Design/
    // Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E6), 저장 본문은 그래프 하나다.
    PrefabArchetypeParts parts(allocator);
    Array<GraphNodeTableEntry> table(allocator);
    if (cooked) {
        if (auto built = BuildCookedArchetypeGraphs(allocator, types, configuration, input,
                                                    parts.graphs, table, failure);
            !built) {
            return Result<Out>::Failure(built.Error());
        }
    } else {
        if (!input.cookedGraphs.IsEmpty()) {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} is an editor archetype input with a cooked graph list",
                       asset.value);
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::CorruptPackage,
                                      ErrorCode::CorruptData, asset);
        }

        if (auto built = BuildBodyArchetypeGraph(allocator, types, configuration, input,
                                                 parts.graphs, table, failure);
            !built) {
            return Result<Out>::Failure(built.Error());
        }
    }

    // 별칭 형식(16.32.6절 U14 — 대상 있음은 Finish가 본다).
    if (auto checked = CheckPrefabAssetAliases(asset, input.aliases.View(), !parts.graphs.IsEmpty(),
                                               false, failure);
        !checked) {
        return Result<Out>::Failure(checked.Error());
    }

    // 접두 별칭(16.33.12·16.33.13절): 중첩이 없어도 대상 M'을 뒤에 완전히 풀었으면 노드 별칭으로
    // 이어진다(이어지지 않는 별칭은 Finish가 버린다).
    if (auto checked = CheckPrefabAssetPathAliases(asset, input.pathAliases.View(), false, failure);
        !checked) {
        return Result<Out>::Failure(checked.Error());
    }

    // 3. 타입 lease, 주소 색인, root 목록(평범한 원형은 경로가 모두 빈 경로다).
    if (auto appended = AppendPrefabAssetAliasParts(input.aliases.View(), parts.aliases);
        !appended) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, appended.Error(), asset);
    }

    if (auto appended =
            AppendPrefabAssetPathAliasParts(input.pathAliases.View(), parts.pathAliases);
        !appended) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, appended.Error(), asset);
    }

    parts.aliasTargetsRequired = true;
    parts.asset = asset;
    parts.resolvedRevision = input.resolvedRevision;
    parts.configuration = configuration;
    parts.nodeInfo = Move(input.nodeInfo);
    parts.layerChangedDefaults = input.refresh.changedDefaults;
    parts.emptiedRequired = input.refresh.emptiedRequired;
    parts.replacedRoots = Move(input.refresh.replacedRoots);
    if (!cooked) {
        return FinishPrefabArchetype(allocator, types, Move(parts), table.View(), failure);
    }

    // 쿠킹 입력: 경로 행·노드 경로 번호·별칭을 쿠킹 칸에서 채운다(16.37.2절 C3).
    if (auto filled = FillCookedArchetypeParts(input, parts); !filled) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, filled.Error(), asset);
    }

    auto finished = FinishPrefabArchetype(allocator, types, Move(parts), table.View(), failure);
    // 마무리의 계약 위반(경로 행 모양·별칭 충돌)은 쿠킹 패키지 값에서 왔으므로 손상이다.
    if (!finished && finished.Error() == ErrorCode::InvalidArgument) {
        Log::Error(LogPrefabArchetype,
                   "Prefab {Prefab} cooked archetype fields are malformed; recook the prefab",
                   asset.value);
        if (failure != nullptr) {
            failure->error = ErrorCode::CorruptData;
            if (failure->code == AssetDiagnosticCode::None) {
                failure->code = AssetDiagnosticCode::CorruptPackage;
            }
        }

        return Result<Out>::Failure(ErrorCode::CorruptData);
    }

    return finished;
}

Result<SharedPtr<const PrefabArchetype>>
FinishPrefabArchetype(Allocator& allocator, TypeRegistry& types, PrefabArchetypeParts&& parts,
                      Span<const GraphNodeTableEntry> table, AssetDiagnostic* failure) noexcept {
    return detail::PrefabArchetypeAccess::Finish(allocator, types, Move(parts), table, failure);
}

namespace detail {

Result<SharedPtr<const PrefabArchetype>>
PrefabArchetypeAccess::Finish(Allocator& allocator, TypeRegistry& types,
                              PrefabArchetypeParts&& parts, Span<const GraphNodeTableEntry> table,
                              AssetDiagnostic* failure) noexcept {
    using Out = SharedPtr<const PrefabArchetype>;
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    const AssetId asset = parts.asset;
    const usize count = parts.nodeInfo.Size();
    // 부품 모양은 호출자(해석·펼치기)의 계약이다 — 어기면 크게 실패한다.
    auto contract = [&](const char* what) noexcept {
        Log::Error(LogPrefabArchetype, "Prefab {Prefab} archetype parts are malformed: {What}",
                   asset.value, what);
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument,
                                  asset);
    };

    if (table.Size() != count) {
        return contract("node table and node info differ in length");
    }

    // 그래프 구간은 이어져 노드 전부를 덮는다(Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md
    // 16.38.1절 E1). import는 다른 그래프 노드이거나 PrefabGraphImportNone이다.
    if (parts.graphs.Size() > MaxPrefabGraphs || (count == 0) != parts.graphs.IsEmpty()) {
        return contract("the graph count does not fit the node count");
    }

    uint32 covered = 0;
    usize leaseRows = 0;
    bool importing = false;
    for (const PrefabArchetypeGraph& graph : parts.graphs) {
        if (graph.firstNode != covered || graph.nodeCount == 0 ||
            graph.nodeCount > MaxPrefabNodes || graph.body.IsEmpty() ||
            !graph.importTypes.IsEmpty()) {
            return contract("a graph range is empty, too large or not contiguous");
        }

        covered += graph.nodeCount;
        leaseRows += graph.types.Size();
        for (const uint32 target : graph.imports) {
            if (target == PrefabGraphImportNone) {
                continue;
            }

            if (target >= count ||
                (target >= graph.firstNode && target < graph.firstNode + graph.nodeCount)) {
                return contract("a graph import is out of range or points into its own graph");
            }
        }

        importing = importing || !graph.imports.IsEmpty();
    }

    if (covered != count) {
        return contract("the graph ranges do not cover every node");
    }

    if (parts.paths.IsEmpty() && !parts.paths.TryPushBack(PrefabArchetypePath(allocator))) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                  asset);
    }

    if (parts.nodePaths.IsEmpty() && !parts.nodePaths.TryResize(count)) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                  asset);
    }

    if (parts.nodePaths.Size() != count) {
        return contract("node paths and node info differ in length");
    }

    if (!parts.paths[0].path.IsEmpty()) {
        return contract("path 0 is not the empty path");
    }

    auto samePath = [](const Array<Guid>& left, const Array<Guid>& right) noexcept {
        bool same = left.Size() == right.Size();
        for (usize step = 0; same && step < left.Size(); ++step) {
            same = left[step] == right[step];
        }

        return same;
    };
    // 경로 행 키(빈 Guid 노드의 주소 Entity) → 행 번호다. 행 수는 노드 수보다 많을 수 있어(지운
    // 층의 접두 행 — 15.20절) 두 겹 훑기 대신 해시로 찾는다.
    HashMap<Guid, uint32> rowKeys(allocator);
    if (!rowKeys.Reserve(parts.paths.Size())) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                  asset);
    }

    uint32 height = 0;
    for (usize index = 0; index < parts.paths.Size(); ++index) {
        const PrefabArchetypePath& row = parts.paths[index];
        if (row.transforms.Size() != row.path.Size()) {
            return contract("a path and its transforms differ in length");
        }

        if (row.entityPath.Size() > MaxPrefabEntityPathDepth) {
            return contract("an entity path is longer than MaxPrefabEntityPathDepth");
        }

        for (const Guid& step : row.entityPath) {
            if (step == Guid{}) {
                return contract("an entity path holds an empty instance id");
            }
        }

        if (row.path.Size() > MaxPrefabNestingDepth) {
            return contract("a path is longer than MaxPrefabNestingDepth");
        }

        // 빈 경로는 0번 하나다(경로 머리를 읽는 쪽이 1번부터 비지 않음에 기댄다).
        if (index != 0 && row.path.IsEmpty()) {
            return contract("a path after path 0 is empty");
        }

        // 경로 끝 중첩 prefab은 빈 경로만 없다(흡수 판정·모양 비교가 기댄다).
        if (row.prefab.IsNull() != row.path.IsEmpty()) {
            return contract("a path row's nested prefab does not match its path");
        }

        for (const Guid& step : row.path) {
            if (step == Guid{}) {
                return contract("a path holds an empty instance id");
            }
        }

        // 같은 경로 행 둘은 경로 번호로 노드를 가를 수 없다. 키가 같으면 실제 경로를 대조하고, 키만
        // 우연히 같으면 그 행만 앞 행 전부와 선형으로 대조한다.
        if (index != 0) {
            auto inserted = rowKeys.Insert(DerivePrefabAddressEntity(row.path.View(), Guid{}),
                                           static_cast<uint32>(index));
            if (!inserted) {
                return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, inserted.Error(),
                                          asset);
            }

            if (inserted.Value() == InsertOutcome::AlreadyPresent) {
                for (usize earlier = 1; earlier < index; ++earlier) {
                    if (samePath(parts.paths[earlier].path, row.path)) {
                        return contract("two path rows hold the same path");
                    }
                }
            }
        }

        height = row.path.Size() > height ? static_cast<uint32>(row.path.Size()) : height;
    }

    for (const uint32 number : parts.nodePaths) {
        if (number >= parts.paths.Size()) {
            return contract("a node path number is out of range");
        }
    }

    auto made = SharedPtr<PrefabArchetype>::TryMake(allocator, allocator);
    if (!made) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, made.Error(), asset);
    }

    PrefabArchetype& archetype = *made.Value();
    if (!archetype.types_.TryReserve(leaseRows) || !archetype.nodeIndex_.Reserve(count) ||
        !archetype.nodeEntities_.TryReserve(count) || !archetype.nodeKeys_.TryReserve(count) ||
        !archetype.nodeTypes_.TryReserve(count)) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                  asset);
    }

    // Entity 경로가 있는 원형은 Entity 유일성을 따로 본다(16.33.2절 O3 — 틀이 겹치는 손상).
    bool framed = false;
    for (const PrefabArchetypePath& row : parts.paths) {
        framed = framed || !row.entityPath.IsEmpty();
    }

    archetype.framed_ = framed;

    HashSet<Guid> entities(allocator);
    if (framed && !entities.Reserve(count)) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                  asset);
    }

    for (const PrefabArchetypeGraph& graph : parts.graphs) {
        for (const WorldBodyType& row : graph.types) {
            auto lease = types.Acquire(row.type);
            if (!lease) {
                return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, lease.Error(), asset);
            }

            archetype.holdsSoftEntityIds_ =
                archetype.holdsSoftEntityIds_ || MayHoldSoftEntityIds(lease.Value());
            (void)archetype.types_.TryPushBack(Move(lease.Value()));
        }
    }

    for (usize index = 0; index < count; ++index) {
        const PrefabArchetypePath& row = parts.paths[parts.nodePaths[index]];
        const Guid key = DerivePrefabAddressEntity(row.path.View(), parts.nodeInfo[index].node);
        const Guid entity =
            row.entityPath.IsEmpty()
                ? key
                : DerivePrefabAddressEntity(row.entityPath.View(), parts.nodeInfo[index].node);
        (void)archetype.nodeEntities_.TryPushBack(entity);
        (void)archetype.nodeKeys_.TryPushBack(key);
        PrefabArchetypeNodeType slot;
        if (table[index].kind == GraphNodeKindDeclaredSubobject) {
            slot.owner = table[index].outer - 1;
            slot.subobject = table[index].subobject;
        } else {
            slot.type = table[index].type;
        }

        (void)archetype.nodeTypes_.TryPushBack(slot);
        if (framed) {
            auto added = entities.Add(entity);
            if (!added) {
                return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, added.Error(), asset);
            }

            if (added.Value() == InsertOutcome::AlreadyPresent) {
                Log::Error(LogPrefabArchetype,
                           "Prefab {Prefab} archetype has two nodes with the same entity (node "
                           "{NodeHigh}:{NodeLow}); the nested entity frames overlap",
                           asset.value, parts.nodeInfo[index].node.high,
                           parts.nodeInfo[index].node.low);
                return ArchetypeFail<Out>(failure, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                                          ErrorCode::InvalidArgument, asset);
            }
        }

        auto inserted = archetype.nodeIndex_.Insert(key, static_cast<uint32>(index));
        if (!inserted) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, inserted.Error(), asset);
        }

        // 주소(경로, NodeGuid)가 같은 노드 둘은 주소로 가를 수 없다(15.17절 — 평범한 원형은
        // ValidatePrefabNodeInfo가 NodeGuid 겹침을 먼저 거부한다).
        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} archetype has two nodes at the same address (node "
                       "{NodeHigh}:{NodeLow}, path length {Length})",
                       asset.value, parts.nodeInfo[index].node.high, parts.nodeInfo[index].node.low,
                       parts.paths[parts.nodePaths[index]].path.Size());
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                                      ErrorCode::InvalidArgument, asset);
        }

        if (table[index].outer == 0 && !archetype.roots_.TryPushBack(static_cast<uint32>(index))) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }
    }

    archetype.asset_ = asset;
    if (auto built = archetype.BuildNetTables(allocator, types, table); !built) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, built.Error(), asset);
    }

    // 그래프 import 타입(16.38.1절 E5 1): 그 원형 노드의 객체 타입이다. 선언 subobject 노드는 소유
    // 노드 타입의 subobject 표로 푼다(소유 노드는 앞 노드라 노드 순서로 한 번 걸으면 된다).
    if (importing) {
        Array<TypeId> objectTypes(allocator);
        if (!objectTypes.TryResize(count)) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }

        for (usize index = 0; index < count; ++index) {
            const PrefabArchetypeNodeType& slot = archetype.nodeTypes_[index];
            if (!(slot.type == TypeId{})) {
                objectTypes[index] = slot.type;
                continue;
            }

            if (slot.owner >= index || objectTypes[slot.owner] == TypeId{}) {
                return contract("a class subobject node has no typed owner before it");
            }

            auto lease = types.Acquire(objectTypes[slot.owner]);
            if (!lease) {
                return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, lease.Error(), asset);
            }

            for (const SubobjectSchema& subobject : lease.Value().Schema().subobjects) {
                if (subobject.id == slot.subobject) {
                    objectTypes[index] = subobject.type;
                }
            }

            if (objectTypes[index] == TypeId{}) {
                return contract("a class subobject node names a subobject its owner type lacks");
            }
        }

        for (PrefabArchetypeGraph& graph : parts.graphs) {
            if (!graph.importTypes.TryReserve(graph.imports.Size())) {
                return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None,
                                          ErrorCode::OutOfMemory, asset);
            }

            for (const uint32 target : graph.imports) {
                (void)graph.importTypes.TryPushBack(
                    target == PrefabGraphImportNone ? TypeId{} : objectTypes[target]);
            }
        }
    }

    // 주소 별칭(16.32.6절 U14): 대상은 정상 색인으로 찾는다(별칭 색인은 아직 없다).
    archetype.paths_ = Move(parts.paths);
    archetype.nodePaths_ = Move(parts.nodePaths);
    archetype.nodeInfo_ = Move(parts.nodeInfo);
    if (!archetype.aliases_.TryReserve(parts.aliases.Size()) ||
        !archetype.aliasNext_.TryReserve(parts.aliases.Size()) ||
        !archetype.aliasIndex_.Reserve(parts.aliases.Size())) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                  asset);
    }

    for (PrefabArchetypePartAlias& part : parts.aliases) {
        if (part.from.instancePath.IsEmpty() ||
            part.from.instancePath.Size() > MaxPrefabNestingDepth) {
            return contract("an alias source path is empty or longer than MaxPrefabNestingDepth");
        }

        const uint32* target = archetype.nodeIndex_.Find(
            DerivePrefabAddressEntity(part.to.instancePath.View(), part.to.node));
        const bool found =
            target != nullptr && archetype.nodeInfo_[*target].node == part.to.node &&
            SamePrefabInstancePath(archetype.paths_[archetype.nodePaths_[*target]].path.View(),
                                   part.to.instancePath.View());
        if (!found) {
            if (parts.aliasTargetsRequired) {
                Log::Error(LogPrefabArchetype,
                           "Prefab {Prefab} alias target node {NodeHigh}:{NodeLow} is not in its "
                           "body",
                           asset.value, part.to.node.high, part.to.node.low);
                return ArchetypeFail<Out>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                          ErrorCode::CorruptData, asset);
            }

            // 층 집합이 대상을 지웠다(옛 주소는 고아 — 지운 원형 노드 주소와 같은 결과).
            continue;
        }

        // 정상 노드에 가려진 별칭은 표에 넣지 않는다(16.32.6절 — 같은 주소의 정상 노드가 답이다;
        // Aliases()를 쓰는 표지 옮기기·층 올리기도 같은 규칙을 따른다).
        const Guid key = DerivePrefabAddressEntity(part.from.instancePath.View(), part.from.node);
        const uint32* normal = archetype.nodeIndex_.Find(key);
        if (normal != nullptr && archetype.nodeInfo_[*normal].node == part.from.node &&
            SamePrefabInstancePath(archetype.paths_[archetype.nodePaths_[*normal]].path.View(),
                                   part.from.instancePath.View())) {
            continue;
        }

        const uint32 row = static_cast<uint32>(archetype.aliases_.Size());
        auto inserted = archetype.aliasIndex_.Insert(key, row);
        if (!inserted) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, inserted.Error(), asset);
        }

        // 같은 주소 Entity의 별칭은 같은 Entity를 뜻한다 — 대상이 같으면 사슬에 잇고(합성 주소),
        // 다르면 한 Entity가 두 노드로 풀리므로 거부한다. 같은 from·같은 대상은 하나로 둔다.
        if (inserted.Value() == InsertOutcome::AlreadyPresent) {
            uint32 last = *archetype.aliasIndex_.Find(key);
            bool repeated = false;
            for (uint32 at = last; at != PrefabArchetype::AliasChainEnd;
                 at = archetype.aliasNext_[at]) {
                const PrefabArchetypeAlias& earlier = archetype.aliases_[at];
                if (earlier.node != *target) {
                    Log::Error(LogPrefabArchetype,
                               "Prefab {Prefab} archetype has alias sources with one address "
                               "entity that lead to different nodes",
                               asset.value);
                    return ArchetypeFail<Out>(failure, AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                                              ErrorCode::InvalidArgument, asset);
                }

                repeated = repeated || (earlier.from.node == part.from.node &&
                                        SamePrefabInstancePath(earlier.from.instancePath.View(),
                                                               part.from.instancePath.View()));
                last = at;
            }

            if (repeated) {
                continue;
            }

            archetype.aliasNext_[last] = row;
        }

        PrefabArchetypeAlias alias(allocator);
        alias.from = Move(part.from);
        alias.node = *target;
        (void)archetype.aliases_.TryPushBack(Move(alias));
        (void)archetype.aliasNext_.TryPushBack(PrefabArchetype::AliasChainEnd);
    }

    // 접두 별칭(16.33.12·16.33.13절): 같은 from은 같은 to여야 하고(아니면 계약 위반) 한 번만 둔다.
    // 사슬이 이어지는 별칭만 남긴다 — to가 경로 행이거나 남은 노드 별칭 from 경로·남은 접두 별칭
    // from의 앞부분이다(대상 중첩을 뒤에 완전히 풀었으면 그 노드 별칭으로, 한 층 풀었으면 다음 접두
    // 별칭으로 이어진다). 나머지는 버린다(층 집합이 대상 중첩을 지웠다 — 옛 주소는 고아).
    if (!parts.pathAliases.IsEmpty()) {
        const usize count = parts.pathAliases.Size();
        Array<uint32> candidates(allocator);
        Array<uint32> candidateNext(allocator);
        HashMap<Guid, uint32> sources(allocator);
        if (!candidates.TryReserve(count) || !candidateNext.TryReserve(count) ||
            !sources.Reserve(count)) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }

        for (usize index = 0; index < count; ++index) {
            const PrefabArchetypePartPathAlias& part = parts.pathAliases[index];
            if (part.from.Size() < 2 || part.from.Size() > MaxPrefabNestingDepth ||
                part.to.IsEmpty() || part.to.Size() >= part.from.Size()) {
                // 올리기는 양쪽에 같은 접두를 붙이고 asset 별칭은 형식 검사가 from 2 이상·to 1을
                // 보장한다 — 여기 오면 펼치기의 계약 위반이라 원형 전체를 거부한다.
                return contract("a path alias source is not 2..MaxPrefabNestingDepth long or its "
                                "target is not shorter");
            }

            // 같은 열쇠 사슬(경로 열쇠는 합성이라 다른 from이 같은 열쇠일 수 있다)에서 같은 from을
            // 찾는다.
            const Guid key = DerivePrefabAddressEntity(part.from.View(), Guid{});
            const uint32 at = static_cast<uint32>(candidates.Size());
            auto inserted = sources.Insert(key, at);
            if (!inserted) {
                return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, inserted.Error(),
                                          asset);
            }

            if (inserted.Value() == InsertOutcome::AlreadyPresent) {
                uint32 last = *sources.Find(key);
                bool repeated = false;
                for (uint32 other = last; other != PrefabArchetype::AliasChainEnd;
                     other = candidateNext[other]) {
                    const PrefabArchetypePartPathAlias& earlier =
                        parts.pathAliases[candidates[other]];
                    if (SamePrefabInstancePath(earlier.from.View(), part.from.View())) {
                        if (!SamePrefabInstancePath(earlier.to.View(), part.to.View())) {
                            Log::Error(LogPrefabArchetype,
                                       "Prefab {Prefab} archetype has one path alias source that "
                                       "leads to different nested placements",
                                       asset.value);
                            return ArchetypeFail<Out>(failure,
                                                      AssetDiagnosticCode::PrefabDuplicateNodeGuid,
                                                      ErrorCode::InvalidArgument, asset);
                        }

                        repeated = true;
                    }

                    last = other;
                }

                if (repeated) {
                    continue;
                }

                candidateNext[last] = at;
            }

            (void)candidates.TryPushBack(static_cast<uint32>(index));
            (void)candidateNext.TryPushBack(PrefabArchetype::AliasChainEnd);
        }

        // 이어지는 앞부분 열쇠다: 경로 행, 노드 별칭 from 경로의 앞부분, 남긴 접두 별칭 from의
        // 앞부분.
        HashSet<Guid> reach(allocator);
        Array<uint8> grounded(allocator);
        if (!grounded.TryResize(candidates.Size())) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }

        auto addPrefixes = [&](Span<const Guid> path) noexcept -> Result<void> {
            for (usize length = 1; length <= path.Size(); ++length) {
                auto added = reach.Add(
                    DerivePrefabAddressEntity(Span<const Guid>(path.Data(), length), Guid{}));
                if (!added) {
                    return Result<void>::Failure(added.Error());
                }
            }

            return Result<void>::Success();
        };
        for (const PrefabArchetypePath& row : archetype.paths_) {
            if (auto added = addPrefixes(row.path.View()); !added) {
                return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, added.Error(), asset);
            }
        }

        for (const PrefabArchetypeAlias& alias : archetype.aliases_) {
            if (auto added = addPrefixes(alias.from.instancePath.View()); !added) {
                return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, added.Error(), asset);
            }
        }

        // 남긴 별칭의 from이 새 앞부분이 되므로 더 남길 것이 없을 때까지 돈다(바퀴마다 하나 이상
        // 남기므로 많아야 별칭 수만큼).
        usize kept = 0;
        for (bool changed = true; changed;) {
            changed = false;
            for (usize at = 0; at < candidates.Size(); ++at) {
                if (grounded[at] != 0) {
                    continue;
                }

                const PrefabArchetypePartPathAlias& part = parts.pathAliases[candidates[at]];
                if (!reach.Contains(DerivePrefabAddressEntity(part.to.View(), Guid{}))) {
                    continue;
                }

                grounded[at] = 1;
                ++kept;
                changed = true;
                if (auto added = addPrefixes(part.from.View()); !added) {
                    return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, added.Error(),
                                              asset);
                }
            }
        }

        // 쿠킹 입력은 이어지는 별칭만 담는다 — 끊긴 별칭은 손상이다(16.37.2절 C3).
        if (parts.pathAliasRowsRequired && kept != candidates.Size()) {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} has {Count} path aliases whose targets lead nowhere",
                       asset.value, candidates.Size() - kept);
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                      ErrorCode::CorruptData, asset);
        }

        if (!archetype.pathAliases_.TryReserve(kept) ||
            !archetype.pathAliasNext_.TryReserve(kept) ||
            !archetype.pathAliasTargetNext_.TryReserve(kept) ||
            !archetype.pathAliasIndex_.Reserve(kept) ||
            !archetype.pathAliasTargetIndex_.Reserve(kept) ||
            !archetype.pathAliasHeads_.Reserve(kept)) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }

        // 열쇠 사슬 끝에 row를 잇는다(예약했으므로 실패하지 않는다).
        auto chain = [&](HashMap<Guid, uint32>& index, Array<uint32>& next, const Guid& key,
                         uint32 row) noexcept {
            auto inserted = index.Insert(key, row);
            if (inserted && inserted.Value() == InsertOutcome::AlreadyPresent) {
                uint32 last = *index.Find(key);
                while (next[last] != PrefabArchetype::AliasChainEnd) {
                    last = next[last];
                }

                next[last] = row;
            }
        };
        for (usize at = 0; at < candidates.Size(); ++at) {
            if (grounded[at] == 0) {
                continue;
            }

            PrefabArchetypePartPathAlias& part = parts.pathAliases[candidates[at]];
            const uint32 row = static_cast<uint32>(archetype.pathAliases_.Size());
            (void)archetype.pathAliasNext_.TryPushBack(PrefabArchetype::AliasChainEnd);
            (void)archetype.pathAliasTargetNext_.TryPushBack(PrefabArchetype::AliasChainEnd);
            chain(archetype.pathAliasIndex_, archetype.pathAliasNext_,
                  DerivePrefabAddressEntity(part.from.View(), Guid{}), row);
            chain(archetype.pathAliasTargetIndex_, archetype.pathAliasTargetNext_,
                  DerivePrefabAddressEntity(part.to.View(), Guid{}), row);
            (void)archetype.pathAliasHeads_.Add(part.from[0]);
            if (part.from.Size() > archetype.pathAliasLongest_) {
                archetype.pathAliasLongest_ = part.from.Size();
            }

            PrefabArchetypePathAlias alias(allocator);
            alias.from = Move(part.from);
            alias.to = Move(part.to);
            (void)archetype.pathAliases_.TryPushBack(Move(alias));
        }
    }

    archetype.variantBase_ = parts.variantBase;
    archetype.resolvedRevision_ = parts.resolvedRevision;
    archetype.configuration_ = parts.configuration;
    archetype.graphs_ = Move(parts.graphs);
    archetype.issues_ = Move(parts.issues);
    archetype.layered_ = Move(parts.layered);
    archetype.layeredBase_ = Move(parts.layeredBase);
    archetype.leases_ = Move(parts.leases);
    archetype.leaseSource_ = Move(parts.leaseSource);
    archetype.maxNestingHeight_ = height;
    archetype.layerChangedDefaults_ = parts.layerChangedDefaults;
    archetype.emptiedRequired_ = parts.emptiedRequired;
    archetype.replacedRoots_ = Move(parts.replacedRoots);
    return Result<Out>::Success(Out(Move(made.Value())));
}

} // namespace detail

Result<bool> SamePrefabArchetypeShape(Allocator& allocator, const PrefabArchetype& a,
                                      const PrefabArchetype& b) noexcept {
    const Span<const PrefabNodeInfo> leftInfo = a.NodeInfo();
    const Span<const PrefabNodeInfo> rightInfo = b.NodeInfo();
    if (leftInfo.Size() != rightInfo.Size() || a.VariantBase() != b.VariantBase()) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < leftInfo.Size(); ++index) {
        const PrefabNodeInfo& left = leftInfo[index];
        const PrefabNodeInfo& right = rightInfo[index];
        if (!(left.node == right.node) || left.kind != right.kind ||
            !(left.subobject == right.subobject) || a.NodePaths()[index] != b.NodePaths()[index]) {
            return Result<bool>::Success(false);
        }
    }

    // 그래프 구간·import 표와 그래프마다 본문 타입 표(TypeId·스키마 버전)다(Docs/Design/Prefab/
    // 30-Pf8cPartialGraphs.ko.md 16.38.1절 E8) — 기본값 지문은 지금 클래스 기본값 판정이라 보지
    // 않는다.
    const Span<const PrefabArchetypeGraph> leftGraphs = a.Graphs();
    const Span<const PrefabArchetypeGraph> rightGraphs = b.Graphs();
    if (leftGraphs.Size() != rightGraphs.Size()) {
        return Result<bool>::Success(false);
    }

    for (usize graph = 0; graph < leftGraphs.Size(); ++graph) {
        const PrefabArchetypeGraph& left = leftGraphs[graph];
        const PrefabArchetypeGraph& right = rightGraphs[graph];
        if (left.firstNode != right.firstNode || left.nodeCount != right.nodeCount ||
            left.imports.Size() != right.imports.Size() ||
            left.types.Size() != right.types.Size()) {
            return Result<bool>::Success(false);
        }

        for (usize slot = 0; slot < left.imports.Size(); ++slot) {
            if (left.imports[slot] != right.imports[slot]) {
                return Result<bool>::Success(false);
            }
        }

        for (usize index = 0; index < left.types.Size(); ++index) {
            if (!(left.types[index].type == right.types[index].type) ||
                left.types[index].schemaVersion != right.types[index].schemaVersion) {
                return Result<bool>::Success(false);
            }
        }
    }

    const Span<const PrefabArchetypePath> leftPaths = a.Paths();
    const Span<const PrefabArchetypePath> rightPaths = b.Paths();
    if (leftPaths.Size() != rightPaths.Size()) {
        return Result<bool>::Success(false);
    }

    for (usize row = 0; row < leftPaths.Size(); ++row) {
        const PrefabArchetypePath& left = leftPaths[row];
        const PrefabArchetypePath& right = rightPaths[row];
        if (left.path.Size() != right.path.Size() ||
            left.transforms.Size() != right.transforms.Size() || left.prefab != right.prefab) {
            return Result<bool>::Success(false);
        }

        for (usize step = 0; step < left.path.Size(); ++step) {
            if (!(left.path[step] == right.path[step])) {
                return Result<bool>::Success(false);
            }
        }

        // Entity 경로가 다르면 노드 Entity가 다르다(Docs/Design/Prefab/24-Pf7e3OneLevel.ko.md
        // 16.33.2절 O3).
        if (!SamePrefabInstancePath(left.entityPath.View(), right.entityPath.View())) {
            return Result<bool>::Success(false);
        }

        // 성분 그대로 비교한다(같은 원형 데이터면 같은 byte — 회전 q·-q도 다르게 본다).
        for (usize step = 0; step < left.transforms.Size(); ++step) {
            const Transform& from = left.transforms[step];
            const Transform& to = right.transforms[step];
            if (!(from.rotation == to.rotation) || !(from.translation == to.translation) ||
                !(from.scale == to.scale)) {
                return Result<bool>::Success(false);
            }
        }
    }

    // 본문 NodeTable(타입·Outer·종류·SubobjectGuid — 원형 번호)이다.
    Array<GraphNodeTableEntry> leftTable(allocator);
    Array<GraphNodeTableEntry> rightTable(allocator);
    if (auto read = ReadPrefabArchetypeNodes(allocator, a, leftTable); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (auto read = ReadPrefabArchetypeNodes(allocator, b, rightTable); !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (leftTable.Size() != rightTable.Size()) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < leftTable.Size(); ++index) {
        const GraphNodeTableEntry& left = leftTable[index];
        const GraphNodeTableEntry& right = rightTable[index];
        if (!(left.type == right.type) || left.outer != right.outer || left.kind != right.kind ||
            !(left.subobject == right.subobject)) {
            return Result<bool>::Success(false);
        }
    }

    return Result<bool>::Success(true);
}

Result<void> AppendPrefabGraphNodeTable(Allocator& allocator, const PrefabArchetypeGraph& graph,
                                        Array<GraphNodeTableEntry>& out) noexcept {
    Array<GraphNodeTableEntry> table(allocator);
    if (auto read =
            ReadGraphNodeTable(allocator, graph.body.View(), MakePrefabGraphLimits(), table);
        !read) {
        return read;
    }

    if (table.Size() != graph.nodeCount) {
        Log::Error(LogPrefabArchetype,
                   "Prefab graph at node {First} holds {Read} nodes but its range says {Count}",
                   graph.firstNode, table.Size(), graph.nodeCount);
        return Result<void>::Failure(ErrorCode::CorruptData);
    }

    if (!out.TryReserve(out.Size() + table.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    // 그래프 지역 outer(지역 번호 + 1)를 원형 번호 + 1로 옮긴다(0 = 그래프 밖은 그대로).
    for (GraphNodeTableEntry entry : table) {
        if (entry.outer != 0) {
            entry.outer += graph.firstNode;
        }

        (void)out.TryPushBack(entry);
    }

    return Result<void>::Success();
}

namespace {

// 정렬·같은 키 하나인 표 added를 into에 합친다(같은 키 행은 same이어야 한다 — 다르면
// InvalidArgument). 실패하면 into는 그대로다.
template <typename Row, typename KeyLess, typename SameRow>
Result<void> MergeSortedGraphRows(Span<const Row> added, Array<Row>& into, KeyLess less,
                                  SameRow same) noexcept {
    for (usize index = 1; index < added.Size(); ++index) {
        if (!less(added[index - 1], added[index])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Array<Row> merged(into.GetAllocator());
    if (!merged.TryReserve(into.Size() + added.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    usize left = 0;
    usize right = 0;
    while (left < into.Size() || right < added.Size()) {
        if (right == added.Size() || (left < into.Size() && less(into[left], added[right]))) {
            (void)merged.TryPushBack(into[left++]);
            continue;
        }

        if (left == into.Size() || less(added[right], into[left])) {
            (void)merged.TryPushBack(added[right++]);
            continue;
        }

        if (!same(into[left], added[right])) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        (void)merged.TryPushBack(into[left++]);
        ++right;
    }

    into = Move(merged);
    return Result<void>::Success();
}

} // namespace

Result<void> MergePrefabGraphTypes(Span<const WorldBodyType> added,
                                   Array<WorldBodyType>& into) noexcept {
    return MergeSortedGraphRows(
        added, into,
        [](const WorldBodyType& left, const WorldBodyType& right) noexcept {
            return GuidLess(left.type, right.type);
        },
        [](const WorldBodyType& left, const WorldBodyType& right) noexcept {
            return left.schemaVersion == right.schemaVersion &&
                   left.classDefaults == right.classDefaults;
        });
}

Result<void> MergePrefabGraphSubobjects(Span<const WorldBodySubobject> added,
                                        Array<WorldBodySubobject>& into) noexcept {
    return MergeSortedGraphRows(
        added, into,
        [](const WorldBodySubobject& left, const WorldBodySubobject& right) noexcept {
            return left.owner != right.owner ? GuidLess(left.owner, right.owner)
                                             : GuidLess(left.subobject, right.subobject);
        },
        [](const WorldBodySubobject& left, const WorldBodySubobject& right) noexcept {
            return left.defaults == right.defaults;
        });
}

Result<void> ReadPrefabArchetypeNodes(Allocator& allocator, const PrefabArchetype& archetype,
                                      Array<GraphNodeTableEntry>& out) noexcept {
    out.Clear();
    if (!out.TryReserve(archetype.NodeCount())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PrefabArchetypeGraph& graph : archetype.Graphs()) {
        if (auto appended = AppendPrefabGraphNodeTable(allocator, graph, out); !appended) {
            return appended;
        }
    }

    return Result<void>::Success();
}

namespace {

// 그래프 지역 참조 번호 → 원형 번호 + 1 표다(RewriteRecordReferences 콜백 user).
struct ArchetypeRecordNumbers {
    const PrefabArchetypeGraph* graph = nullptr;
};

Result<uint32> ArchetypeRecordNumber(uint32 wire, void* user) noexcept {
    const PrefabArchetypeGraph& graph = *static_cast<ArchetypeRecordNumbers*>(user)->graph;
    if ((wire & GraphExternalReferenceBit) != 0) {
        const uint32 slot = wire & ~GraphExternalReferenceBit;
        if (slot == 0 || slot > graph.imports.Size()) {
            return Result<uint32>::Failure(ErrorCode::CorruptData);
        }

        const uint32 target = graph.imports[slot - 1];
        return Result<uint32>::Success(target == PrefabGraphImportNone ? 0 : target + 1);
    }

    if (wire > graph.nodeCount) {
        return Result<uint32>::Failure(ErrorCode::CorruptData);
    }

    return Result<uint32>::Success(wire + graph.firstNode);
}

} // namespace

Result<void> ReadPrefabArchetypeRecords(Allocator& allocator, TypeRegistry& types,
                                        const PrefabArchetype& archetype,
                                        Array<GraphNodeTableEntry>& out,
                                        Array<uint8>& storage) noexcept {
    storage.Clear();
    if (auto read = ReadPrefabArchetypeNodes(allocator, archetype, out); !read) {
        return read;
    }

    // 그래프 하나는 지역 번호가 곧 원형 번호이고 import가 없다(byte 그대로).
    const Span<const PrefabArchetypeGraph> graphs = archetype.Graphs();
    if (graphs.Size() <= 1) {
        return Result<void>::Success();
    }

    usize total = 0;
    for (const GraphNodeTableEntry& entry : out) {
        total += entry.record.Size();
    }

    // 다 담을 만큼 미리 잡으므로 storage는 더 자라지 않는다(사본 위치가 그대로다).
    if (!storage.TryReserve(total)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (GraphNodeTableEntry& entry : out) {
        const usize at = storage.Size();
        (void)storage.TryAppend(entry.record);
        entry.record = Span<const uint8>(storage.Data() + at, entry.record.Size());
    }

    for (const PrefabArchetypeGraph& graph : graphs) {
        ArchetypeRecordNumbers numbers{&graph};
        const bool identity = graph.firstNode == 0 && graph.imports.IsEmpty();
        for (uint32 node = graph.firstNode; node < graph.firstNode + graph.nodeCount; ++node) {
            const Span<const uint8> record = out[node].record;
            if (record.IsEmpty()) {
                continue;
            }

            const usize at = static_cast<usize>(record.Data() - storage.Data());
            auto rewritten = RewriteRecordReferences(
                allocator, types, Span<uint8>(storage.Data() + at, record.Size()),
                &ArchetypeRecordNumber, &numbers);
            if (!rewritten) {
                if (rewritten.Error() == ErrorCode::CorruptData) {
                    Log::Error(LogPrefabArchetype,
                               "Prefab {Prefab} node {Node} record holds a reference outside its "
                               "graph's nodes and imports",
                               archetype.Asset().value, node);
                }

                return Result<void>::Failure(rewritten.Error());
            }

            // 걷지 못한 자리의 번호는 옮길 수 없다 — 항등 표가 아니면 틀린 대상을 읽게 된다.
            if (rewritten.Value().unknownMembers != 0 && !identity) {
                Log::Error(LogPrefabArchetype,
                           "Prefab {Prefab} node {Node} record has {Count} members the schema "
                           "walk cannot renumber; partial graph references would be misread",
                           archetype.Asset().value, node, rewritten.Value().unknownMembers);
                return Result<void>::Failure(ErrorCode::InvalidArgument);
            }
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
