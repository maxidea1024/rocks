#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Base/Compiler.h>
#include <Prefab/PrefabCookFlatten.h>

#if ROCKS_WITH_EDITOR_DATA

#include "PrefabArchetypeFinish.h"
#include "PrefabBodyNodes.h"
#include <AssetRuntime/PerPlatformResolver.h>
#include <Base/Endian.h>
#include <Base/Guid.h>
#include <Core/Algorithms.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectAccessContext.h>
#include <Object/ObjectRegistry.h>
#include <Object/ObjectRegistryOptions.h>
#include <Object/PathKey.h>
#include <Object/PropertyPath.h>
#include <Platform/Atomics.h>
#include <Platform/Memory.h>
#include <Prefab/PrefabAlias.h>
#include <Prefab/PrefabGraphStage.h>
#include <Prefab/PrefabLimits.h>
#include <Serialization/Record.h>
#include <World/Actor.generated.h>
#include <World/LevelSaveChecks.h>
#include <World/LevelStrip.h>
#include <WorldBody/WorldBodyRegistryBinding.h>

namespace rocks {

namespace {

constexpr LogCategory LogPrefabCook{"Prefab"};

// 쿠킹 임시 Registry 문맥이다(상위 64bit 표지 + 일련번호 — 펼치기 문맥과 갈린다).
constexpr uint64 PrefabCookContextHigh = 0x5046434f4f4b4354ull;
uint64 NextPrefabCookContext = 0;

// 진단을 채우고 error로 실패한다(code가 None이면 앞 진단 코드를 둔다 — 할당 실패는 코드 없음).
Result<void> CookFail(AssetDiagnostic* failure, AssetDiagnosticCode code, ErrorCode error,
                      AssetId asset) noexcept {
    if (failure != nullptr) {
        if (error == ErrorCode::OutOfMemory) {
            failure->code = AssetDiagnosticCode::None;
        } else if (code != AssetDiagnosticCode::None) {
            failure->code = code;
        }

        failure->error = error;
        failure->asset = asset;
    }

    return Result<void>::Failure(error);
}

// 쿠킹 EditorOnly 검증 위반 코드의 에셋 진단 코드다.
AssetDiagnosticCode CookViolationCode(LevelDiagnosticCode code) noexcept {
    switch (code) {
    case LevelDiagnosticCode::EditorOnlyRoot:
        return AssetDiagnosticCode::EditorOnlyRoot;
    case LevelDiagnosticCode::EditorOnlyAttachment:
        return AssetDiagnosticCode::EditorOnlyAttachment;
    case LevelDiagnosticCode::EditorOnlyStrongReference:
        return AssetDiagnosticCode::EditorOnlyStrongReference;
    default:
        return AssetDiagnosticCode::None;
    }
}

// nodes에서 handle의 노드 번호다(없으면 nodes 수 — 로그용).
usize CookNodeIndex(Span<const ObjectHandle> nodes, ObjectHandle handle) noexcept {
    for (usize index = 0; index < nodes.Size(); ++index) {
        if (nodes[index] == handle) {
            return index;
        }
    }

    return nodes.Size();
}

// 쿠킹 다시 쓰기 한 번이다(임시 Registry 수명 안).
class PrefabCookFlattener {
public:
    PrefabCookFlattener(Allocator& allocator, TypeRegistry& types, const PrefabArchetype& editor,
                        PrefabCookedArchetype& out, AssetDiagnostic* failure) noexcept
        : allocator_(allocator), types_(types), editor_(editor), out_(out), failure_(failure),
          keep_(allocator), kept_(allocator), keptInfo_(allocator), keptEntities_(allocator),
          omittedHandles_(allocator), omittedEntities_(allocator), graphs_(allocator),
          softUses_(allocator), classUses_(allocator) {
    }

    // 쿠킹 대상 프로파일과, 검증만 할 때 함께 읽을 플랫폼별 값이다.
    void SetPlatform(StringView profileId, Span<PrefabPlatformRead> reads) noexcept {
        profileId_ = profileId;
        reads_ = reads;
    }

    // 본문을 올리고 검증·빼기·Cooked 인코딩까지 한다(registry가 살아 있는 동안). checkOnly면
    // 올리기와 EditorOnly 검증(1–2)만 한다.
    Result<void> Rewrite(ObjectRegistry& registry, const ObjectAccessContext& access,
                         bool checkOnly) noexcept {
        WorldBodyStagePtr stage;
        Array<RootRef<Object>> held(allocator_);
        auto result = RewriteStaged(registry, access, stage, held, checkOnly);
        // Registry를 닫기 전에 그것을 가리키는 것을 모두 놓는다.
        for (RootRef<Object>& root : held) {
            root.Reset();
        }

        stage = WorldBodyStagePtr();
        return result;
    }

    // 남은 노드로 원형 부품을 만들어 마무리한다(Registry를 닫은 뒤).
    Result<void> Finish(const ContentHash& cookedRevision) noexcept {
        PrefabArchetypeParts parts(allocator_);
        Array<GraphNodeTableEntry> table(allocator_);
        // 쿠킹 본문은 남은 노드의 부분 그래프 목록이다(남은 노드 0개면 그래프가 없다 —
        // Docs/Design/Prefab/30-Pf8cPartialGraphs.ko.md 16.38.1절 E7). 그래프마다 Cooked 표 판정을
        // 한다.
        if (!parts.graphs.TryReserve(graphs_.Size()) || !table.TryReserve(kept_.Size())) {
            return CookFail(failure_, AssetDiagnosticCode::None, ErrorCode::OutOfMemory, Asset());
        }

        for (PrefabArchetypeGraph& graph : graphs_) {
            AssetDiagnosticCode code = AssetDiagnosticCode::None;
            WorldBodyTableOptions options;
            options.configuration = ClassDefaultsConfiguration::Cooked;
            options.label = "Prefab body";
            options.diagnostic = &code;
            const WorldBodyTables tables{graph.types.View(), graph.subobjects.View()};
            if (auto judged =
                    CheckWorldBodyTables(allocator_, types_, tables, options, graph.judged);
                !judged) {
                return CookFail(failure_, code, judged.Error(), Asset());
            }

            if (auto read = AppendPrefabGraphNodeTable(allocator_, graph, table); !read) {
                return CookFail(failure_, AssetDiagnosticCode::None, read.Error(), Asset());
            }

            (void)parts.graphs.TryPushBack(Move(graph));
        }

        graphs_.Clear();
        parts.asset = Asset();
        parts.resolvedRevision = cookedRevision;
        parts.configuration = ClassDefaultsConfiguration::Cooked;
        parts.nodeInfo = Move(keptInfo_);
        if (auto filled = FillLayout(parts); !filled) {
            return CookFail(failure_, AssetDiagnosticCode::None, filled.Error(), Asset());
        }

        // 남긴 노드 별칭은 대상이 있다. 접두 별칭은 버린 노드 별칭(대상이 EditorOnly)으로만
        // 이어지던 것을 Finish가 버린다(옛 주소가 고아 — 16.37.2절 C5 5). 남은 칸은 사슬이 모두
        // 이어져 게임 해석(둘 다 참)을 지난다.
        parts.aliasTargetsRequired = true;
        parts.pathAliasRowsRequired = false;
        auto finished =
            FinishPrefabArchetype(allocator_, types_, Move(parts), table.View(), failure_);
        if (!finished) {
            return Result<void>::Failure(finished.Error());
        }

        out_.archetype = Move(finished.Value());
        out_.softUses = Move(softUses_);
        out_.classUses = Move(classUses_);
        return Result<void>::Success();
    }

    // 뺀 노드 수다.
    uint32 Omitted() const noexcept {
        return static_cast<uint32>(omittedHandles_.Size());
    }

private:
    // 편집기 원형 부분 그래프를 함께 올린다(16.38.1절 E5·E7).
    using WorldBodyStagePtr = UniquePtr<PrefabGraphStage>;

    AssetId Asset() const noexcept {
        return editor_.Asset();
    }

    Result<void> RewriteStaged(ObjectRegistry& registry, const ObjectAccessContext& access,
                               WorldBodyStagePtr& stage, Array<RootRef<Object>>& held,
                               bool checkOnly) noexcept {
        Span<const ObjectHandle> nodes;
        {
            // transaction은 Registry보다 먼저 끝난다(Commit하지 않고 나가면 생성 역순 Rollback).
            ConstructionContext transaction(registry, access);
            if (auto staged = Stage(registry, access, transaction, stage, held); !staged) {
                return staged;
            }

            nodes = stage->Nodes();
        }

        if (auto checked = Validate(registry, access, nodes); !checked) {
            return checked;
        }

        if (checkOnly) {
            return ReadPlatformValues(registry, access, nodes);
        }

        if (auto marked = MarkOmitted(registry, access, nodes); !marked) {
            return marked;
        }

        if (auto stripped = StripKeptActors(registry, access, nodes); !stripped) {
            return stripped;
        }

        if (kept_.IsEmpty()) {
            Log::Warning(LogPrefabCook,
                         "Prefab {Prefab} has only editor-only nodes; it is cooked empty",
                         Asset().value);
            return Result<void>::Success();
        }

        // 나누기는 편집기 원형의 그래프 구간 그대로다: 그래프마다 남은 첫 노드의 새 번호가
        // 시작이고, 남은 노드가 없는 그래프는 없앤다(16.38.1절 E7 — 그래프 수가 줄기만 한다).
        Array<uint32> starts(allocator_);
        uint32 keptSoFar = 0;
        for (const PrefabArchetypeGraph& graph : editor_.Graphs()) {
            const uint32 begin = keptSoFar;
            for (uint32 node = graph.firstNode; node < graph.firstNode + graph.nodeCount; ++node) {
                keptSoFar += keep_[node] != 0 ? 1u : 0u;
            }

            if (keptSoFar != begin && !starts.TryPushBack(begin)) {
                return CookFail(failure_, AssetDiagnosticCode::None, ErrorCode::OutOfMemory,
                                Asset());
            }
        }

        const PrefabOmittedNodes omitted{omittedHandles_.View(), omittedEntities_.View()};
        if (auto made = EncodePrefabGraphs(
                allocator_, registry, types_, access, ClassDefaultsConfiguration::Cooked,
                kept_.View(), keptInfo_.View(), keptEntities_.View(), starts.View(), graphs_,
                failure_, &omitted, &softUses_, &classUses_, profileId_);
            !made) {
            if (failure_ != nullptr) {
                failure_->asset = Asset();
            }

            return made;
        }

        return Result<void>::Success();
    }

    // reads_의 값을 올린 객체에서 읽는다.
    Result<void> ReadPlatformValues(ObjectRegistry& registry, const ObjectAccessContext& access,
                                    Span<const ObjectHandle> nodes) noexcept {
        if (reads_.IsEmpty()) {
            return Result<void>::Success();
        }

        Array<uint8> keyWire(allocator_);
        PathKeyValue key;
        key.kind = ValueKind::Name;
        key.text = profileId_;
        if (auto made = AppendPathKey(key, keyWire); !made) {
            return CookFail(failure_, AssetDiagnosticCode::None, made.Error(), Asset());
        }

        const PathKey keys[] = {{ValueKind::Name, keyWire.View()}};
        for (PrefabPlatformRead& read : reads_) {
            auto done = ReadPlatformValue(registry, access, nodes, keys, read);
            if (!done) {
                Log::Error(LogPrefabCook,
                           "Prefab {Prefab} node {Node} per-platform value could not be read for "
                           "profile {Profile}: {Error}",
                           Asset().value, read.node, profileId_, ErrorCodeName(done.Error()));
                return CookFail(failure_, AssetDiagnosticCode::None, done.Error(), Asset());
            }
        }

        return Result<void>::Success();
    }

    Result<void> ReadPlatformValue(ObjectRegistry& registry, const ObjectAccessContext& access,
                                   Span<const ObjectHandle> nodes, Span<const PathKey> keys,
                                   PrefabPlatformRead& read) noexcept {
        const PerPlatformFields fields = PerPlatformFieldsOf(read.type);
        const usize depth = read.path.Size();
        if (read.node >= nodes.Size() || depth == 0 || depth >= MaxPropertyPathSteps ||
            fields.perPlatform == Guid{}) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        PathStep steps[MaxPropertyPathSteps];
        for (usize index = 0; index < depth; ++index) {
            steps[index].fieldId = read.path[index];
        }

        steps[depth] = PathStep{fields.perPlatform, 0, PathSelector::Key};
        const Span<const PathStep> path(steps, depth + 1);
        FieldValue value(allocator_);
        PropertyPathFailure why;
        auto found =
            PathRead(registry, access, nodes[read.node], PropertyPath{path, keys}, value, &why);
        if (!found && why.reason == PropertyPathError::KeyNotFound) {
            steps[depth] = PathStep{fields.defaultValue};
            found = PathRead(registry, access, nodes[read.node], PropertyPath{path}, value);
        }

        if (!found) {
            return found;
        }

        // 값 필드 하나의 저장 byte다(FieldValueWire.h WriteValueWire와 같다).
        switch (value.kind) {
        case ValueKind::Bool:
            read.wireType = static_cast<uint32>(WireType::Bool);
            read.byteCount = sizeof(uint8);
            read.bytes[0] = value.boolean ? uint8{1} : uint8{0};
            return Result<void>::Success();
        case ValueKind::Float32:
            read.wireType = static_cast<uint32>(WireType::F32);
            read.byteCount = sizeof(uint32);
            StoreLittleEndian<uint32>(read.bytes, platform::BitCast<uint32>(value.float32));
            return Result<void>::Success();
        case ValueKind::Int32:
            read.wireType = static_cast<uint32>(WireType::I64);
            read.byteCount = sizeof(uint64);
            StoreLittleEndian<uint64>(read.bytes, static_cast<uint64>(value.signedInteger));
            return Result<void>::Success();
        default:
            return Result<void>::Failure(ErrorCode::Unsupported);
        }
    }

    // 1: 편집기 본문을 Editor 구성으로 올리고 root를 공개한다.
    Result<void> Stage(ObjectRegistry& registry, const ObjectAccessContext& access,
                       ConstructionContext& transaction, WorldBodyStagePtr& stage,
                       Array<RootRef<Object>>& held) noexcept {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyLoadOptions load;
        load.limits = MakePrefabGraphLimits();
        load.configuration = ClassDefaultsConfiguration::Editor;
        // 함수 없는 이벤트 바인딩은 게임에서 버려지므로 쿠킹 본문에도 두지 않는다.
        load.keepUnresolvedEventBindings = false;
        load.label = "Prefab body";
        load.diagnostic = &code;
        auto made = WorldBodyStagePtr::TryMake(allocator_, allocator_);
        if (!made) {
            return CookFail(failure_, AssetDiagnosticCode::None, made.Error(), Asset());
        }

        stage = Move(made.Value());
        if (auto begun = stage->Begin(registry, types_, access, editor_, load, {}); !begun) {
            return CookFail(failure_, code, begun.Error(), Asset());
        }

        auto staged = stage->Stage(transaction, nullptr, nullptr);
        if (!staged) {
            return CookFail(failure_, code, staged.Error(), Asset());
        }

        const Span<const uint32> roots = editor_.Roots();
        Array<ObjectHandle> rootHandles(allocator_);
        if (!held.TryResize(roots.Size()) || !rootHandles.TryReserve(roots.Size())) {
            return CookFail(failure_, AssetDiagnosticCode::None, ErrorCode::OutOfMemory, Asset());
        }

        for (const uint32 root : roots) {
            (void)rootHandles.TryPushBack(staged.Value()[root]);
        }

        if (auto committed = transaction.Commit(rootHandles.View(), held.View()); !committed) {
            return CookFail(failure_, code, committed.Error(), Asset());
        }

        if (auto bound = stage->Finish(); !bound) {
            return CookFail(failure_, code, bound.Error(), Asset());
        }

        if (stage->Nodes().Size() != editor_.NodeCount()) {
            Log::Error(LogPrefabCook,
                       "Prefab {Prefab} body staged {Count} nodes but the archetype has {Nodes}",
                       Asset().value, stage->Nodes().Size(), editor_.NodeCount());
            return CookFail(failure_, AssetDiagnosticCode::PrefabNodeTableMismatch,
                            ErrorCode::InvalidArgument, Asset());
        }

        return Result<void>::Success();
    }

    // 2: 쿠킹 EditorOnly 검증(레벨 쿠킹과 같은 규칙)이다.
    Result<void> Validate(ObjectRegistry& registry, const ObjectAccessContext& access,
                          Span<const ObjectHandle> nodes) noexcept {
        Array<ObjectHandle> roots(allocator_);
        if (!roots.TryReserve(editor_.Roots().Size())) {
            return CookFail(failure_, AssetDiagnosticCode::None, ErrorCode::OutOfMemory, Asset());
        }

        for (const uint32 root : editor_.Roots()) {
            (void)roots.TryPushBack(nodes[root]);
        }

        Array<LevelDiagnostic> found(allocator_);
        auto checked = ValidateEditorOnlyObjects(registry, types_, access, roots.View(), found);
        if (checked) {
            return checked;
        }

        if (found.IsEmpty()) {
            Log::Error(LogPrefabCook, "Prefab {Prefab} editor-only check could not run: {Error}",
                       Asset().value, ErrorCodeName(checked.Error()));
            return CookFail(failure_, AssetDiagnosticCode::None, checked.Error(), Asset());
        }

        for (const LevelDiagnostic& violation : found) {
            Log::Error(
                LogPrefabCook, "Prefab {Prefab} node {Node} field {Field}: {Violation} {Target}",
                Asset().value, CookNodeIndex(nodes, violation.object), violation.fieldPath.View(),
                LevelDiagnosticCodeName(violation.code), CookNodeIndex(nodes, violation.target));
        }

        if (failure_ != nullptr) {
            failure_->detail = found.Size();
        }

        return CookFail(failure_, CookViolationCode(found[0].code), ErrorCode::InvalidArgument,
                        Asset());
    }

    // 3: Outer 사슬에 EditorOnly 클래스 객체가 있는 노드를 뺀다(노드 순서는 Outer가 앞이다).
    Result<void> MarkOmitted(ObjectRegistry& registry, const ObjectAccessContext& access,
                             Span<const ObjectHandle> nodes) noexcept {
        auto fail = [&](ErrorCode error) noexcept {
            return CookFail(failure_, AssetDiagnosticCode::None, error, Asset());
        };
        HashSet<ObjectHandle> omitted(allocator_);
        if (!keep_.TryResize(nodes.Size())) {
            return fail(ErrorCode::OutOfMemory);
        }

        const Span<const PrefabNodeInfo> info = editor_.NodeInfo();
        for (usize index = 0; index < nodes.Size(); ++index) {
            auto type = registry.AcquireType(access, nodes[index]);
            if (!type) {
                return fail(type.Error());
            }

            bool drop = HasFlag(type.Value().Schema().flags, TypeFlags::EditorOnly);
            if (!drop) {
                auto outer = registry.GetOuter(access, nodes[index]);
                if (!outer) {
                    return fail(outer.Error());
                }

                drop = omitted.Contains(outer.Value());
            }

            keep_[index] = drop ? 0 : 1;
            if (drop) {
                auto added = omitted.Add(nodes[index]);
                if (!added) {
                    return fail(added.Error());
                }

                const Guid entity = editor_.NodeEntity(static_cast<uint32>(index));
                if (!omittedHandles_.TryPushBack(nodes[index]) ||
                    !omittedEntities_.TryPushBack(entity)) {
                    return fail(ErrorCode::OutOfMemory);
                }

                continue;
            }

            if (!kept_.TryPushBack(nodes[index]) || !keptInfo_.TryPushBack(info[index]) ||
                !keptEntities_.TryPushBack(editor_.NodeEntity(static_cast<uint32>(index)))) {
                return fail(ErrorCode::OutOfMemory);
            }
        }

        algo::Sort(omittedHandles_.View(), &ObjectHandleLess);
        algo::Sort(omittedEntities_.View(), &GuidLess);
        out_.omitted = static_cast<uint32>(omittedHandles_.Size());
        return Result<void>::Success();
    }

    // 남는 Actor의 components에서 뺀 Component를 순서를 지켜 뺀다.
    Result<void> StripKeptActors(ObjectRegistry& registry, const ObjectAccessContext& access,
                                 Span<const ObjectHandle> nodes) noexcept {
        if (omittedHandles_.IsEmpty()) {
            return Result<void>::Success();
        }

        for (usize index = 0; index < nodes.Size(); ++index) {
            if (keep_[index] == 0) {
                continue;
            }

            auto type = registry.AcquireType(access, nodes[index]);
            if (!type) {
                return CookFail(failure_, AssetDiagnosticCode::None, type.Error(), Asset());
            }

            auto actor = types_.IsA(type.Value().Schema().id, GeneratedType<Actor>::Id());
            if (!actor) {
                return CookFail(failure_, AssetDiagnosticCode::None, actor.Error(), Asset());
            }

            if (!actor.Value()) {
                continue;
            }

            if (auto removed = StripEditorOnlyComponents(registry, access, nodes[index]);
                !removed) {
                return CookFail(failure_, AssetDiagnosticCode::None, removed.Error(), Asset());
            }
        }

        return Result<void>::Success();
    }

    // 남은 노드의 경로 번호, 경로 행 모두, 대상이 남은 주소 별칭(대상 정규 주소), 접두 별칭
    // 모두다.
    Result<void> FillLayout(PrefabArchetypeParts& parts) noexcept {
        const Span<const uint32> nodePaths = editor_.NodePaths();
        if (!nodePaths.IsEmpty()) {
            if (!parts.nodePaths.TryReserve(kept_.Size())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            for (usize index = 0; index < keep_.Size(); ++index) {
                if (keep_[index] != 0) {
                    (void)parts.nodePaths.TryPushBack(nodePaths[index]);
                }
            }
        }

        if (!parts.paths.TryReserve(editor_.Paths().Size())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        for (const PrefabArchetypePath& row : editor_.Paths()) {
            PrefabArchetypePath copy(allocator_);
            if (!copy.path.TryAppend(row.path.View()) ||
                !copy.entityPath.TryAppend(row.entityPath.View()) ||
                !copy.transforms.TryAppend(row.transforms.View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            copy.prefab = row.prefab;
            (void)parts.paths.TryPushBack(Move(copy));
        }

        for (const PrefabArchetypeAlias& alias : editor_.Aliases()) {
            if (alias.node >= keep_.Size() || keep_[alias.node] == 0) {
                continue;
            }

            PrefabArchetypePartAlias part(allocator_);
            if (!part.from.instancePath.TryAppend(alias.from.instancePath.View())) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }

            part.from.node = alias.from.node;
            if (auto made = editor_.NodeAddress(alias.node, part.to); !made) {
                return made;
            }

            if (!parts.aliases.TryPushBack(Move(part))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        for (const PrefabArchetypePathAlias& alias : editor_.PathAliases()) {
            PrefabArchetypePartPathAlias part(allocator_);
            if (!part.from.TryAppend(alias.from.View()) || !part.to.TryAppend(alias.to.View()) ||
                !parts.pathAliases.TryPushBack(Move(part))) {
                return Result<void>::Failure(ErrorCode::OutOfMemory);
            }
        }

        return Result<void>::Success();
    }

    Allocator& allocator_;
    TypeRegistry& types_;
    const PrefabArchetype& editor_;
    PrefabCookedArchetype& out_;
    AssetDiagnostic* failure_ = nullptr;
    StringView profileId_{};
    Span<PrefabPlatformRead> reads_{};
    // 노드마다 남는지(1)다.
    Array<uint8> keep_;
    Array<ObjectHandle> kept_;
    Array<PrefabNodeInfo> keptInfo_;
    Array<Guid> keptEntities_;
    Array<ObjectHandle> omittedHandles_;
    Array<Guid> omittedEntities_;
    // 남은 노드의 Cooked 부분 그래프와 그 Soft 쓰임(그래프마다 합침)이다.
    Array<PrefabArchetypeGraph> graphs_;
    Array<WorldBodySoftUse> softUses_;
    // 남은 본문 값이 고른 클래스다(그래프마다 합침).
    Array<TypeId> classUses_;
};

// flattener의 본문 단계를 정책 없는 임시 Registry 안에서 한다(names pool — 닫기 실패는 Error
// 로그, 단계가 지났으면 그 오류).
Result<void> RunPrefabCookStaged(Allocator& allocator, TypeRegistry& types, NamePool* names,
                                 const PrefabArchetype& editor, PrefabCookFlattener& flattener,
                                 bool checkOnly, AssetDiagnostic* failure) noexcept {
    const AssetId asset = editor.Asset();
    RegistryOptions options;
    options.names = names;
    const uint64 sequence =
        platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(&NextPrefabCookContext, uint64{1});
    ObjectRegistry registry(allocator, types, ContextId{PrefabCookContextHigh, sequence + 1},
                            options);
    const ObjectAccessContext access = registry.OwnerAccess();
    // 호출자가 다른 Registry의 접근 scope 안(예: 레벨 쿠킹 재인코드의 임시 Registry)에서 불러도
    // 임시 Registry 접근은 그 Registry 문맥으로 한다 — 바깥 scope가 남으면 WrongContext다.
    ObjectAccessScope scope(access);
    WorldBodyRegistryBinding binding("Prefab", asset.value, "cooking");
    Result<void> rewritten = Result<void>::Success();
    for (const PrefabArchetypeGraph& graph : editor.Graphs()) {
        if (WorldBodyNeedsBinding(types, graph.types.View())) {
            rewritten = binding.Bind(registry);
            break;
        }
    }

    if (rewritten) {
        rewritten = flattener.Rewrite(registry, access, checkOnly);
    }

    const auto closed = registry.Shutdown(access);
    binding.Release(closed.IsOk());
    if (!closed) {
        Log::Error(LogPrefabCook,
                   "Prefab {Prefab} cook flatten could not close its temporary registry: "
                   "{Error}",
                   asset.value, ErrorCodeName(closed.Error()));
        if (rewritten) {
            return CookFail(failure, AssetDiagnosticCode::None, closed.Error(), asset);
        }
    }

    if (!rewritten) {
        if (failure != nullptr && failure->error == ErrorCode::None) {
            failure->error = rewritten.Error();
            failure->asset = asset;
        }

        return rewritten;
    }

    return Result<void>::Success();
}

} // namespace

Result<void> CheckPrefabArchetypeEditorOnly(Allocator& allocator, TypeRegistry& types,
                                            NamePool* names, const PrefabArchetype& archetype,
                                            AssetDiagnostic* failure, StringView profileId,
                                            Span<PrefabPlatformRead> reads) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    const AssetId asset = archetype.Asset();
    if (names == nullptr || archetype.Configuration() != ClassDefaultsConfiguration::Editor) {
        Log::Error(LogPrefabCook,
                   "Prefab {Prefab} editor-only check needs a name pool and an editor archetype",
                   asset.value);
        return CookFail(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument, asset);
    }

    if (archetype.NodeCount() == 0 && reads.IsEmpty()) {
        return Result<void>::Success();
    }

    PrefabCookedArchetype unused(allocator);
    PrefabCookFlattener flattener(allocator, types, archetype, unused, failure);
    flattener.SetPlatform(profileId, reads);
    return RunPrefabCookStaged(allocator, types, names, archetype, flattener, true, failure);
}

Result<void> CookPrefabArchetype(Allocator& allocator, TypeRegistry& types, NamePool* names,
                                 const PrefabArchetype& editor, const ContentHash& cookedRevision,
                                 PrefabCookedArchetype& out, AssetDiagnostic* failure,
                                 StringView profileId) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    out.archetype = SharedPtr<const PrefabArchetype>();
    out.softUses.Clear();
    out.classUses.Clear();
    out.omitted = 0;
    const AssetId asset = editor.Asset();
    if (names == nullptr || editor.Configuration() != ClassDefaultsConfiguration::Editor ||
        cookedRevision == ContentHash{}) {
        Log::Error(LogPrefabCook,
                   "Prefab {Prefab} cook flatten needs a name pool, an editor archetype and a "
                   "cooked revision",
                   asset.value);
        return CookFail(failure, AssetDiagnosticCode::None, ErrorCode::InvalidArgument, asset);
    }

    PrefabCookFlattener flattener(allocator, types, editor, out, failure);
    flattener.SetPlatform(profileId, {});
    if (editor.NodeCount() != 0) {
        if (auto rewritten =
                RunPrefabCookStaged(allocator, types, names, editor, flattener, false, failure);
            !rewritten) {
            return rewritten;
        }
    }

    auto finished = flattener.Finish(cookedRevision);
    if (!finished) {
        out.archetype = SharedPtr<const PrefabArchetype>();
        out.softUses.Clear();
        out.classUses.Clear();
        if (failure != nullptr && failure->error == ErrorCode::None) {
            failure->error = finished.Error();
            failure->asset = asset;
        }
    }

    return finished;
}

namespace {

void ClearPrefabCookedFields(PrefabCookedFields& out) noexcept {
    out.body.Clear();
    out.cookedGraphs.Clear();
    out.nodeInfo.Clear();
    out.bodyTypes.Clear();
    out.bodySubobjects.Clear();
    out.cookedPaths.Clear();
    out.cookedNodePaths.Clear();
    out.cookedAliases.Clear();
    out.cookedPathAliases.Clear();
    out.objectCount = 0;
    out.cookedRevision = ContentHash{};
}

// MakePrefabCookedFields 본체다(out은 비어 있다 — 실패하면 부른 쪽이 다시 비운다).
Result<void> FillPrefabCookedFields(const PrefabArchetype& cooked,
                                    PrefabCookedFields& out) noexcept {
    if (cooked.Configuration() != ClassDefaultsConfiguration::Cooked ||
        cooked.ResolvedRevision() == ContentHash{}) {
        Log::Error(LogPrefabCook,
                   "Prefab {Prefab} cooked fields need a cooked archetype with a cooked revision",
                   cooked.Asset().value);
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = out.nodeInfo.GetAllocator();
    // 본문은 부분 그래프 byte를 이은 것이고, asset 표는 그래프 표의 합집합이다(Docs/Design/Prefab/
    // 30-Pf8cPartialGraphs.ko.md 16.38.1절 E6).
    const Span<const PrefabArchetypeGraph> graphs = cooked.Graphs();
    usize bodyBytes = 0;
    for (const PrefabArchetypeGraph& graph : graphs) {
        bodyBytes += graph.body.Size();
    }

    if (!out.body.TryReserve(bodyBytes) || !out.cookedGraphs.TryReserve(graphs.Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const PrefabArchetypeGraph& graph : graphs) {
        PrefabCookedGraph row(allocator);
        row.byteCount = static_cast<uint32>(graph.body.Size());
        row.nodeCount = graph.nodeCount;
        if (!row.types.TryAppend(graph.types.View()) ||
            !row.subobjects.TryAppend(graph.subobjects.View()) ||
            !row.imports.TryAppend(graph.imports.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        auto types = MergePrefabGraphTypes(graph.types.View(), out.bodyTypes);
        auto subobjects =
            types ? MergePrefabGraphSubobjects(graph.subobjects.View(), out.bodySubobjects)
                  : Result<void>::Failure(types.Error());
        if (!subobjects) {
            if (subobjects.Error() != ErrorCode::OutOfMemory) {
                Log::Error(LogPrefabCook,
                           "Prefab {Prefab} cooked graph at node {First} has a type table that "
                           "disagrees with another graph",
                           cooked.Asset().value, graph.firstNode);
            }

            return subobjects;
        }

        (void)out.body.TryAppend(graph.body.View());
        (void)out.cookedGraphs.TryPushBack(Move(row));
    }

    if (!out.nodeInfo.TryAppend(cooked.NodeInfo()) ||
        !out.cookedNodePaths.TryAppend(cooked.NodePaths()) ||
        !out.cookedPaths.TryReserve(cooked.Paths().Size()) ||
        !out.cookedAliases.TryReserve(cooked.Aliases().Size()) ||
        !out.cookedPathAliases.TryReserve(cooked.PathAliases().Size())) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    out.objectCount = cooked.NodeCount();
    out.cookedRevision = cooked.ResolvedRevision();
    for (const PrefabArchetypePath& row : cooked.Paths()) {
        PrefabCookedPath path(allocator);
        if (!path.path.TryAppend(row.path.View()) ||
            !path.entityPath.TryAppend(row.entityPath.View()) ||
            !path.transforms.TryAppend(row.transforms.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        path.prefab = row.prefab;
        (void)out.cookedPaths.TryPushBack(Move(path));
    }

    for (const PrefabArchetypeAlias& alias : cooked.Aliases()) {
        PrefabCookedAlias row(allocator);
        if (!row.from.instancePath.TryAppend(alias.from.instancePath.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        row.from.node = alias.from.node;
        if (auto made = cooked.NodeAddress(alias.node, row.to); !made) {
            return made;
        }

        (void)out.cookedAliases.TryPushBack(Move(row));
    }

    for (const PrefabArchetypePathAlias& alias : cooked.PathAliases()) {
        PrefabCookedPathAlias row(allocator);
        if (!row.from.TryAppend(alias.from.View()) || !row.to.TryAppend(alias.to.View())) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }

        (void)out.cookedPathAliases.TryPushBack(Move(row));
    }

    algo::Sort(out.cookedAliases.View(), &PrefabCookedAliasLess);
    algo::Sort(out.cookedPathAliases.View(), &PrefabCookedPathAliasLess);
    return Result<void>::Success();
}

} // namespace

Result<void> MakePrefabCookedFields(const PrefabArchetype& cooked,
                                    PrefabCookedFields& out) noexcept {
    ClearPrefabCookedFields(out);
    auto filled = FillPrefabCookedFields(cooked, out);
    if (!filled) {
        ClearPrefabCookedFields(out);
    }

    return filled;
}

} // namespace rocks

#endif
