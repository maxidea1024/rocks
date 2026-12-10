#include <Core/Diagnostics/Log.h>
#include <Prefab/PrefabArchetype.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabPlacement.generated.h>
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
      nodeIndex_(allocator), roots_(allocator), types_(allocator), judged_(allocator) {
}

Result<uint32> PrefabArchetype::FindNode(const Guid& node) const noexcept {
    if (const uint32* index = nodeIndex_.Find(node)) {
        return Result<uint32>::Success(*index);
    }

    return Result<uint32>::Failure(ErrorCode::NotFound);
}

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
    Allocator& allocator = out.nested.GetAllocator();
    bool copied = out.body.TryAppend(body) && out.nodeInfo.TryAppend(asset.nodeInfo.View()) &&
                  out.bodyTypes.TryAppend(asset.bodyTypes.View()) &&
                  out.bodySubobjects.TryAppend(asset.bodySubobjects.View()) &&
                  CopyPrefabOverrideSet(asset.overrides, out.overrides) &&
                  out.nested.TryReserve(asset.nested.Size()) &&
                  out.crossReferences.TryReserve(asset.crossReferences.Size());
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
    // 0. 구성 칸은 PF6c 펼치기가 쓴다 — 그 전에는 버리고 본문만 해석하지 않는다(이중 방어 —
    // GetPrefabArchetype이 먼저 거부한다).
    if (!input.base.IsNull() || input.nested.Size() != 0 || input.crossReferences.Size() != 0 ||
        !IsEmptyPrefabOverrideSet(input.overrides)) {
        Log::Error(LogPrefabArchetype,
                   "Prefab {Prefab} archetype input is a variant or holds nested prefabs; "
                   "resolving such input arrives with nesting expansion (PF6c)",
                   asset.value);
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::Unsupported,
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

    // 2. NodeTable과 objectCount, 노드 정보.
    Array<GraphNodeTableEntry> table(allocator);
    if (auto read =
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

    if (auto checked =
            ValidatePrefabNodeInfo(allocator, input.body.View(), input.nodeInfo.View(), failure);
        !checked) {
        return ArchetypeForward<Out>(failure, checked.Error(), asset);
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

    // 3. 타입 lease, NodeGuid 색인, root 목록.
    auto made = SharedPtr<PrefabArchetype>::TryMake(allocator, allocator);
    if (!made) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, made.Error(), asset);
    }

    PrefabArchetype& archetype = *made.Value();
    if (!archetype.types_.TryReserve(input.bodyTypes.Size()) ||
        !archetype.nodeIndex_.Reserve(input.nodeInfo.Size())) {
        return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                  asset);
    }

    for (const WorldBodyType& row : input.bodyTypes) {
        auto lease = types.Acquire(row.type);
        if (!lease) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, lease.Error(), asset);
        }

        archetype.holdsSoftEntityIds_ =
            archetype.holdsSoftEntityIds_ || MayHoldSoftEntityIds(lease.Value());
        (void)archetype.types_.TryPushBack(Move(lease.Value()));
    }

    for (usize index = 0; index < input.nodeInfo.Size(); ++index) {
        auto inserted =
            archetype.nodeIndex_.Insert(input.nodeInfo[index].node, static_cast<uint32>(index));
        if (!inserted) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, inserted.Error(), asset);
        }

        if (table[index].outer == 0 && !archetype.roots_.TryPushBack(static_cast<uint32>(index))) {
            return ArchetypeFail<Out>(failure, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                      asset);
        }
    }

    archetype.asset_ = asset;
    archetype.resolvedRevision_ = input.resolvedRevision;
    archetype.configuration_ = configuration;
    archetype.judged_ = Move(check);
    archetype.body_ = Move(input.body);
    archetype.nodeInfo_ = Move(input.nodeInfo);
    archetype.bodyTypes_ = Move(input.bodyTypes);
    archetype.bodySubobjects_ = Move(input.bodySubobjects);
    return Result<Out>::Success(Out(Move(made.Value())));
}

} // namespace rocks
