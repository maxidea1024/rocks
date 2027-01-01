#include <Prefab/PrefabVanished.h>

#include "PrefabArchetypeFinish.h"
#include "PrefabBodyNodes.h"
#include "PrefabEmptiedRequiredHooks.h"
#include "PrefabVanishedArchetype.h"

#include <AssetRuntime/AssetDiagnosticCode.h>
#include <Core/Containers/HashSet.h>
#include <Core/Diagnostics/Log.h>
#include <Object/ConstructionContext.h>
#include <Object/ObjectRegistry.h>
#include <ObjectSerialization/ObjectGraph.h>
#include <Platform/Atomics.h>
#include <Prefab/PrefabAsset.generated.h>
#include <Prefab/PrefabBody.h>
#include <Prefab/PrefabLimits.h>
#include <World/VanishedComponents.h>
#include <WorldBody/WorldBody.h>
#include <WorldBody/WorldBodyRegistryBinding.h>

// 사라진 선언 부분을 가진 prefab 본문의 정리다(Docs/Design/Prefab/39-VanishedSubobjects.ko.md
// 16.46.6절). 노드 번호로 짝을 맞추는 표(교차 참조 행·노드 정보)는 옛 번호 → 새 번호 표로 옮긴다.
namespace rocks {

namespace {

constexpr LogCategory LogPrefabVanished{"Prefab"};

// 정리에 쓰는 임시 Registry 문맥 ID의 high다(ASCII "PFVANISH" — low는 프로세스 원자 순번).
constexpr uint64 VanishedContextHigh = 0x504656414e495348ull;
uint64 NextVanishedContext = 0;

// 본문에서 없어진 노드의 새 번호 자리다.
constexpr uint32 DroppedNode = NumericLimits<uint32>::Max();

Result<void> VanishedFail(AssetDiagnostic* failure, AssetId asset, ErrorCode error,
                          AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
    if (failure != nullptr) {
        failure->asset = asset;
        failure->error = error;
        failure->code = code;
    }

    return Result<void>::Failure(error);
}

// 입력 하나의 정리다. 모두 지역에 만든 뒤 마지막에 입력을 바꾼다.
class VanishedRefresh {
public:
    VanishedRefresh(Allocator& allocator, TypeRegistry& types, NamePool& names,
                    PrefabArchetypeInput& input, AssetDiagnostic* failure) noexcept
        : allocator_(allocator), types_(types), names_(names), input_(input), failure_(failure),
          check_(allocator), table_(allocator), replaced_(allocator), nodes_(allocator),
          info_(allocator), renumbered_(allocator), encoded_(allocator), rows_(allocator),
          aliases_(allocator), roots_(allocator) {
    }

    Result<void> Run() noexcept {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        WorldBodyTableOptions options;
        options.configuration = ClassDefaultsConfiguration::Editor;
        options.label = "Prefab body";
        options.diagnostic = &code;
        const WorldBodyTables tables{input_.bodyTypes.View(), input_.bodySubobjects.View()};
        if (auto judged = CheckWorldBodyTables(allocator_, types_, tables, options, check_);
            !judged) {
            return Fail(judged.Error(), code);
        }

        // 모양이 틀린 본문은 그대로 둔다. 해석이 같은 것을 보고 그 오류를 낸다.
        if (auto read =
                ReadGraphNodeTable(allocator_, input_.body.View(), MakePrefabGraphLimits(), table_);
            !read) {
            return read.Error() == ErrorCode::OutOfMemory ? Fail(read.Error())
                                                          : Result<void>::Success();
        }

        if (table_.Size() != input_.objectCount || table_.Size() != input_.nodeInfo.Size()) {
            return Result<void>::Success();
        }

        if (auto loaded = LoadAndEncode(); !loaded) {
            return loaded;
        }

        if (auto moved = MoveRows(); !moved) {
            return moved;
        }

        if (auto moved = MoveAliases(); !moved) {
            return moved;
        }

        if (auto noted = NoteReplacedRoots(); !noted) {
            return noted;
        }

        Apply();
        return Result<void>::Success();
    }

private:
    Result<void> Fail(ErrorCode error,
                      AssetDiagnosticCode code = AssetDiagnosticCode::None) noexcept {
        return VanishedFail(failure_, input_.asset, error, code);
    }

    Result<void> LoadAndEncode() noexcept {
        RegistryOptions options;
        options.names = &names_;
        const uint64 sequence = platform::AtomicFetchAdd<platform::MemoryOrder::Relaxed>(
            &NextVanishedContext, uint64{1});
        ObjectRegistry registry(allocator_, types_, ContextId{VanishedContextHigh, sequence + 1},
                                options);
        const ObjectAccessContext access = registry.OwnerAccess();
        // 호출자의 Registry 접근 범위가 남아 있으면 임시 Registry의 객체를 읽지 못한다.
        ObjectAccessScope scope(access);
        Array<RootRef<Object>> held(allocator_);
        WorldBodyRegistryBinding binding("Prefab", input_.asset.value,
                                         "dropping removed class subobjects");
        Result<void> done = Result<void>::Success();
        if (WorldBodyNeedsBinding(types_, input_.bodyTypes.View())) {
            if (auto bound = binding.Bind(registry); !bound) {
                done = Fail(bound.Error());
            }
        }

        if (done) {
            done = Load(registry, access, held);
        }

        if (done) {
            done = CollectNodes(registry, access, held.View());
        }

        if (done) {
            if (auto made =
                    EncodeRefreshedPrefabBody(allocator_, registry, types_, access, nodes_.View(),
                                              info_.View(), encoded_, failure_);
                !made) {
                if (failure_ != nullptr && failure_->asset.IsNull()) {
                    failure_->asset = input_.asset;
                }

                done = Result<void>::Failure(made.Error());
            }
        }

        for (RootRef<Object>& root : held) {
            root.Reset();
        }

        const auto closed = registry.Shutdown(access);
        binding.Release(closed.IsOk());
        if (!closed) {
            Log::Error(LogPrefabVanished,
                       "Prefab {Prefab} could not close the temporary registry used to drop "
                       "removed class subobjects: {Error}",
                       input_.asset.value, ErrorCodeName(closed.Error()));
            if (done) {
                return Fail(closed.Error());
            }
        }

        return done;
    }

    Result<void> Load(ObjectRegistry& registry, const ObjectAccessContext& access,
                      Array<RootRef<Object>>& held) noexcept {
        AssetDiagnosticCode code = AssetDiagnosticCode::None;
        PrefabEmptiedRequiredHooks hooks;
        WorldBodyLoadOptions load;
        load.limits = MakePrefabGraphLimits();
        load.configuration = ClassDefaultsConfiguration::Editor;
        load.keepUnresolvedEventBindings = true;
        load.label = "Prefab body";
        load.diagnostic = &code;
        load.hooks = &hooks;
        load.judged = &check_;
        const WorldBodyTables tables{input_.bodyTypes.View(), input_.bodySubobjects.View()};
        auto stage =
            BeginWorldBody(allocator_, registry, types_, access, input_.body.View(), tables, load);
        if (!stage) {
            return Fail(stage.Error(), code);
        }

        if (auto valid = ValidateWorldBody(*stage.Value()); !valid) {
            return Fail(valid.Error(), code);
        }

        Array<uint32> roots(allocator_);
        for (usize node = 0; node < table_.Size(); ++node) {
            if (table_[node].outer == 0 && !roots.TryPushBack(static_cast<uint32>(node))) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }

        if (!held.TryResize(roots.Size())) {
            return Fail(ErrorCode::OutOfMemory);
        }

        ConstructionContext transaction(registry, access);
        WorldBodyPrepare prepare;
        prepare.prepare = &VanishedRefresh::Relocate;
        prepare.user = this;
        if (auto committed =
                CommitWorldBody(*stage.Value(), transaction, roots.View(), held.View(), prepare);
            !committed) {
            return Fail(committed.Error(), code);
        }

        emptied_ = hooks.emptied;
        if (!nodes_.TryAppend(stage.Value()->Nodes())) {
            return Fail(ErrorCode::OutOfMemory);
        }

        return Result<void>::Success();
    }

    static Result<void> Relocate(ConstructionContext& transaction, Span<const ObjectHandle> nodes,
                                 void* user) noexcept {
        auto& self = *static_cast<VanishedRefresh*>(user);
        return RelocateVanishedComponents(self.allocator_, transaction, self.input_.body.View(),
                                          nodes, {}, &self.replaced_);
    }

    // nodes_를 살아 있는 노드(저장 순서)와 새로 생긴 선언 부분으로 바꾸고 번호 표를 만든다.
    Result<void> CollectNodes(ObjectRegistry& registry, const ObjectAccessContext& access,
                              Span<const RootRef<Object>> held) noexcept {
        Array<ObjectHandle> live(allocator_);
        HashSet<ObjectHandle> listed(allocator_);
        if (!live.TryReserve(nodes_.Size()) || !renumbered_.TryReserve(nodes_.Size()) ||
            !info_.TryReserve(nodes_.Size()) || !listed.Reserve(nodes_.Size())) {
            return Fail(ErrorCode::OutOfMemory);
        }

        for (usize node = 0; node < nodes_.Size(); ++node) {
            if (nodes_[node].IsNull()) {
                (void)renumbered_.TryPushBack(DroppedNode);
                continue;
            }

            (void)renumbered_.TryPushBack(static_cast<uint32>(live.Size()));
            (void)live.TryPushBack(nodes_[node]);
            (void)info_.TryPushBack(input_.nodeInfo[node]);
            if (!listed.Add(nodes_[node])) {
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
        for (const ObjectHandle node : reached) {
            if (!listed.Contains(node) && !live.TryPushBack(node)) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }

        nodes_ = Move(live);
        return Result<void>::Success();
    }

    Result<void> MoveRows() noexcept {
        if (!rows_.TryReserve(input_.crossReferences.Size())) {
            return Fail(ErrorCode::OutOfMemory);
        }

        // 번호 표는 순서를 지키므로 행의 정렬도 그대로다.
        for (PrefabCrossReference& row : input_.crossReferences) {
            // 범위 밖은 해석이 거부한다.
            const uint32 referrer =
                row.referrer < renumbered_.Size() ? renumbered_[row.referrer] : row.referrer;
            if (referrer == DroppedNode) {
                ++droppedRows_;
                continue;
            }

            PrefabCrossReference copy(rows_.GetAllocator());
            if (auto made =
                    GeneratedType<PrefabCrossReference>::CopyValue(copy, row, rows_.GetAllocator());
                !made) {
                return Fail(made.Error());
            }

            copy.referrer = referrer;
            (void)rows_.TryPushBack(Move(copy));
        }

        return Result<void>::Success();
    }

    Result<void> MoveAliases() noexcept {
        HashSet<Guid> gone(allocator_);
        for (usize node = 0; node < renumbered_.Size(); ++node) {
            if (renumbered_[node] == DroppedNode && !gone.Add(input_.nodeInfo[node].node)) {
                return Fail(ErrorCode::OutOfMemory);
            }
        }

        if (!aliases_.TryReserve(input_.aliases.Size())) {
            return Fail(ErrorCode::OutOfMemory);
        }

        for (const PrefabNodeAlias& alias : input_.aliases) {
            // toPath가 있으면 중첩 안을 가리킨다. 그 대상은 중첩 prefab의 해석이 정한다.
            if (alias.toPath.IsEmpty() && gone.Contains(alias.to)) {
                continue;
            }

            PrefabNodeAlias copy(aliases_.GetAllocator());
            if (auto made =
                    GeneratedType<PrefabNodeAlias>::CopyValue(copy, alias, aliases_.GetAllocator());
                !made) {
                return Fail(made.Error());
            }

            (void)aliases_.TryPushBack(Move(copy));
        }

        return Result<void>::Success();
    }

    Result<void> NoteReplacedRoots() noexcept {
        for (const ReplacedVanishedRoot& row : replaced_) {
            for (usize node = 0; node < nodes_.Size(); ++node) {
                if (nodes_[node] != row.root) {
                    continue;
                }

                PrefabReplacedRoot entry(roots_.GetAllocator());
                entry.from.node = input_.nodeInfo[row.vanished].node;
                entry.to.node = encoded_.nodeInfo[node].node;
                if (!roots_.TryPushBack(Move(entry))) {
                    return Fail(ErrorCode::OutOfMemory);
                }

                break;
            }
        }

        return Result<void>::Success();
    }

    void Apply() noexcept {
        if (droppedRows_ != 0) {
            Log::Warning(LogPrefabVanished,
                         "Prefab {Prefab} dropped {Count} references to nested prefab objects held "
                         "by parts its classes no longer declare",
                         input_.asset.value, droppedRows_);
        }

        input_.body = Move(encoded_.bytes);
        input_.objectCount = static_cast<uint32>(encoded_.nodeInfo.Size());
        input_.nodeInfo = Move(encoded_.nodeInfo);
        input_.bodyTypes = Move(encoded_.description.types);
        input_.bodySubobjects = Move(encoded_.description.subobjects);
        input_.crossReferences = Move(rows_);
        input_.aliases = Move(aliases_);
        input_.refresh.replacedRoots = Move(roots_);
        input_.refresh.emptiedRequired = emptied_;
        input_.refresh.changedDefaults = !check_.changedDefaults.IsEmpty();
    }

    Allocator& allocator_;
    TypeRegistry& types_;
    NamePool& names_;
    PrefabArchetypeInput& input_;
    AssetDiagnostic* failure_ = nullptr;
    WorldBodyTableCheck check_;
    Array<GraphNodeTableEntry> table_;
    Array<ReplacedVanishedRoot> replaced_;
    Array<ObjectHandle> nodes_;
    // nodes_ 앞쪽(저장된 노드)의 노드 정보다.
    Array<PrefabNodeInfo> info_;
    // 옛 노드 번호마다 새 번호다(사라졌으면 DroppedNode).
    Array<uint32> renumbered_;
    PrefabBodyEncodeResult encoded_;
    Array<PrefabCrossReference> rows_;
    Array<PrefabNodeAlias> aliases_;
    Array<PrefabReplacedRoot> roots_;
    usize droppedRows_ = 0;
    bool emptied_ = false;
};

} // namespace

Result<bool> HasVanishedPrefabSubobjects(TypeRegistry& types,
                                         Span<const WorldBodySubobject> rows) noexcept {
    for (const WorldBodySubobject& row : rows) {
        auto owner = types.Acquire(row.owner);
        if (!owner) {
            if (owner.Error() == ErrorCode::NotFound) {
                continue;
            }

            return Result<bool>::Failure(owner.Error());
        }

        bool declared = false;
        for (const SubobjectSchema& subobject : owner.Value().Schema().subobjects) {
            declared = declared || subobject.id == row.subobject;
        }

        if (!declared) {
            return Result<bool>::Success(true);
        }
    }

    return Result<bool>::Success(false);
}

Result<bool> HasVanishedPrefabNodes(TypeRegistry& types,
                                    const PrefabArchetype& archetype) noexcept {
    for (const PrefabArchetypeGraph& graph : archetype.Graphs()) {
        auto vanished = HasVanishedPrefabSubobjects(types, graph.subobjects.View());
        if (!vanished || vanished.Value()) {
            return vanished;
        }
    }

    return Result<bool>::Success(false);
}

Result<void> RefreshVanishedPrefabInput(Allocator& allocator, TypeRegistry& types,
                                        ClassDefaultsConfiguration configuration, NamePool* names,
                                        PrefabArchetypeInput& input,
                                        AssetDiagnostic* failure) noexcept {
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (configuration != ClassDefaultsConfiguration::Editor || IsCookedPrefabInput(input) ||
        input.body.IsEmpty()) {
        return Result<void>::Success();
    }

    auto vanished = HasVanishedPrefabSubobjects(types, input.bodySubobjects.View());
    if (!vanished) {
        return VanishedFail(failure, input.asset, vanished.Error());
    }

    if (!vanished.Value()) {
        return Result<void>::Success();
    }

    if (names == nullptr) {
        Log::Error(LogPrefabVanished,
                   "Prefab {Prefab} has class subobjects its classes no longer declare, and no "
                   "name pool was given to drop them",
                   input.asset.value);
        return VanishedFail(failure, input.asset, ErrorCode::InvalidArgument);
    }

    return VanishedRefresh(allocator, types, *names, input, failure).Run();
}

Result<void> AppendPrefabLayerReplacedRoots(const PrefabArchetype& layer, Span<const Guid> prefix,
                                            Array<PrefabReplacedRoot>& out) noexcept {
    auto raise = [&](const PrefabNodeAddress& from, PrefabNodeAddress& to) noexcept {
        to.node = from.node;
        return to.instancePath.TryAppend(prefix) &&
               to.instancePath.TryAppend(from.instancePath.View());
    };
    for (const PrefabReplacedRoot& row : layer.ReplacedRoots()) {
        if (prefix.Size() + row.from.instancePath.Size() > MaxPrefabNestingDepth) {
            continue;
        }

        PrefabReplacedRoot raised(out.GetAllocator());
        if (!raise(row.from, raised.from) || !raise(row.to, raised.to) ||
            !out.TryPushBack(Move(raised))) {
            return Result<void>::Failure(ErrorCode::OutOfMemory);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
