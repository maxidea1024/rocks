#include "PrefabArchetypeFinish.h"
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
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
    : body_(allocator), nodeInfo_(allocator), bodyTypes_(allocator), bodySubobjects_(allocator),
      nodePaths_(allocator), nodeEntities_(allocator), nodeKeys_(allocator), paths_(allocator),
      nodeIndex_(allocator), aliases_(allocator), aliasIndex_(allocator), aliasNext_(allocator),
      roots_(allocator), issues_(allocator), layered_(allocator), types_(allocator),
      judged_(allocator) {
}

Guid PrefabArchetype::NodeEntity(uint32 node) const noexcept {
    if (node >= nodeEntities_.Size()) {
        platform::Fatal("PrefabArchetype::NodeEntity node out of range");
    }

    return nodeEntities_[node];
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

Result<void> CopyPrefabArchetypeInput(const Package& package, const PrefabAsset& asset, AssetId id,
                                      const ContentHash& resolvedRevision,
                                      PrefabArchetypeInput& out,
                                      AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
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
    Allocator& allocator = out.nested.GetAllocator();
    bool copied = out.body.TryAppend(body) && out.nodeInfo.TryAppend(asset.nodeInfo.View()) &&
                  out.bodyTypes.TryAppend(asset.bodyTypes.View()) &&
                  out.bodySubobjects.TryAppend(asset.bodySubobjects.View()) &&
                  CopyPrefabOverrideSet(asset.overrides, out.overrides) &&
                  out.nested.TryReserve(asset.nested.Size()) &&
                  out.crossReferences.TryReserve(asset.crossReferences.Size()) &&
                  out.aliases.TryReserve(asset.aliases.Size());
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

    if (!copied) {
        return ArchetypeFail<void>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory, id);
    }

    out.base = asset.base.asset;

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

    // 1. 표 판정(11.2절 — 해석된 원형은 spawn용이라 읽기 전용 열기가 없다).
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
            return ArchetypeFail<Out>(failure, code, judged.Error(), asset);
        }
    }

    // 2. NodeTable과 objectCount, 노드 정보. 빈 본문(노드 0 — graph는 노드 0개를 담지 못해 byte가
    // 없다, 16.29.12절)은 노드 0 원형이 된다: 놓기 override가 최상위 Actor를 더할 때만 놓인다.
    Array<GraphNodeTableEntry> table(allocator);
    if (input.body.IsEmpty()) {
        if (input.objectCount != 0 || !input.nodeInfo.IsEmpty() || !input.bodyTypes.IsEmpty() ||
            !input.bodySubobjects.IsEmpty()) {
            Log::Error(LogPrefabArchetype,
                       "Prefab {Prefab} body is empty but its object count is {Count} and it has "
                       "{Nodes} node info rows, {Types} body types and {Subobjects} body "
                       "subobjects",
                       asset.value, input.objectCount, input.nodeInfo.Size(),
                       input.bodyTypes.Size(), input.bodySubobjects.Size());
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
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

        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                  read.Error(), asset);
    }

    if (table.Size() != input.objectCount) {
        Log::Error(LogPrefabArchetype,
                   "Prefab {Prefab} body has {Nodes} nodes but its object count is {Count}",
                   asset.value, table.Size(), input.objectCount);
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                  ErrorCode::CorruptData, asset);
    }

    if (!input.body.IsEmpty()) {
        if (auto checked = ValidatePrefabNodeInfo(allocator, input.body.View(),
                                                  input.nodeInfo.View(), failure);
            !checked) {
            return ArchetypeForward<Out>(failure, checked.Error(), asset);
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
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::PrefabNodeTableMismatch,
                                      ErrorCode::CorruptData, asset);
        }
    }

    // 별칭 형식(16.32.6절 U14 — 대상 있음은 Finish가 본다).
    if (auto checked = CheckPrefabAssetAliases(asset, input.aliases.View(), !input.body.IsEmpty(),
                                               false, failure);
        !checked) {
        return Result<Out>::Failure(checked.Error());
    }

    // 3. 타입 lease, 주소 색인, root 목록(평범한 원형은 경로가 모두 빈 경로다).
    PrefabArchetypeParts parts(allocator);
    if (auto appended = AppendPrefabAssetAliasParts(input.aliases.View(), parts.aliases);
        !appended) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, appended.Error(), asset);
    }

    parts.aliasTargetsRequired = true;
    parts.asset = asset;
    parts.resolvedRevision = input.resolvedRevision;
    parts.configuration = configuration;
    parts.judged = Move(check);
    parts.body = Move(input.body);
    parts.nodeInfo = Move(input.nodeInfo);
    parts.bodyTypes = Move(input.bodyTypes);
    parts.bodySubobjects = Move(input.bodySubobjects);
    return FinishPrefabArchetype(allocator, types, Move(parts), table.View(), failure);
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
    if (!archetype.types_.TryReserve(parts.bodyTypes.Size()) ||
        !archetype.nodeIndex_.Reserve(count) || !archetype.nodeEntities_.TryReserve(count) ||
        !archetype.nodeKeys_.TryReserve(count)) {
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

    for (const WorldBodyType& row : parts.bodyTypes) {
        auto lease = types.Acquire(row.type);
        if (!lease) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, lease.Error(), asset);
        }

        archetype.holdsSoftEntityIds_ =
            archetype.holdsSoftEntityIds_ || MayHoldSoftEntityIds(lease.Value());
        (void)archetype.types_.TryPushBack(Move(lease.Value()));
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

    archetype.asset_ = asset;
    archetype.variantBase_ = parts.variantBase;
    archetype.resolvedRevision_ = parts.resolvedRevision;
    archetype.configuration_ = parts.configuration;
    archetype.judged_ = Move(parts.judged);
    archetype.body_ = Move(parts.body);
    archetype.bodyTypes_ = Move(parts.bodyTypes);
    archetype.bodySubobjects_ = Move(parts.bodySubobjects);
    archetype.issues_ = Move(parts.issues);
    archetype.layered_ = Move(parts.layered);
    archetype.layeredBase_ = Move(parts.layeredBase);
    archetype.maxNestingHeight_ = height;
    archetype.layerChangedDefaults_ = parts.layerChangedDefaults;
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

    // 본문 타입 표(TypeId·스키마 버전)다 — 기본값 지문은 지금 클래스 기본값 판정이라 보지 않는다.
    const Span<const WorldBodyType> leftTypes = a.BodyTypes();
    const Span<const WorldBodyType> rightTypes = b.BodyTypes();
    if (leftTypes.Size() != rightTypes.Size()) {
        return Result<bool>::Success(false);
    }

    for (usize index = 0; index < leftTypes.Size(); ++index) {
        if (!(leftTypes[index].type == rightTypes[index].type) ||
            leftTypes[index].schemaVersion != rightTypes[index].schemaVersion) {
            return Result<bool>::Success(false);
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

    // 본문 NodeTable(타입·Outer·종류·SubobjectGuid)이다.
    Array<GraphNodeTableEntry> leftTable(allocator);
    Array<GraphNodeTableEntry> rightTable(allocator);
    if (auto read = ReadGraphNodeTable(allocator, a.Body(), MakePrefabGraphLimits(), leftTable);
        !read) {
        return Result<bool>::Failure(read.Error());
    }

    if (auto read = ReadGraphNodeTable(allocator, b.Body(), MakePrefabGraphLimits(), rightTable);
        !read) {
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

} // namespace rocks
