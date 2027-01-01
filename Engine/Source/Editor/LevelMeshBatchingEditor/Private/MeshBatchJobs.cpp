#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshBatchJobs.h"

#include "LevelMeshBatchingEditorLog.h"
#include "MeshBatchProgress.h"
#include "MeshBatchSummary.h"

#include <AssetDatabase/AssetIndex.h>
#include <AssetDatabase/AssetService.h>
#include <AssetDatabase/EditorPackageSet.h>
#include <AssetDatabase/OpenedPackages.h>
#include <AssetRuntime/AssetDiagnostic.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Text/String.h>
#include <EditorBackend/AssetEditing/AssetCreateInitializer.h>
#include <EditorBackend/AssetEditing/AssetNameChoice.h>
#include <EditorBackend/AssetEditing/AssetOperationGroup.h>
#include <EditorBackend/AssetEditing/AssetOperationReport.h>
#include <EditorBackend/AssetEditing/AssetWriteScope.h>
#include <EditorBackend/AssetEditing/EditorAssetSession.h>
#include <EditorBackend/Documents/EditDocument.h>
#include <EditorBackend/WorldEditing/ComponentActions.h>
#include <EditorBackend/WorldEditing/MeshBatchActions.h>
#include <EditorBackend/WorldEditing/PlacedPrefab.h>
#include <LevelAssets/LevelMeshBatchActor.generated.h>
#include <LevelAssets/LevelMeshBatchActor.h>
#include <LevelMeshBatching/LevelMeshBatch.h>
#include <LevelMeshBatching/MeshBatchReport.h>
#include <Prefab/PrefabAsset.generated.h>
#include <World/Actor.generated.h>
#include <World/World.h>

// 메뉴가 시키는 레벨 메시 묶기다(Docs/Design/RocksStrata 58.5절).
namespace rocks::editor {

namespace {

// 원본 레벨을 잠깐 여는 World의 실행 문맥이다. 묶기는 한 번에 하나만 돈다.
constexpr ContextId EditorBatchingContext{0x45444d4553484241ull, 1};

// 논리 경로의 마지막 이름이다.
StringView LastNameOf(StringView path) noexcept {
    usize start = 0;
    for (usize index = 0; index < path.ByteCount(); ++index) {
        if (path.Data()[index] == '/') {
            start = index + 1;
        }
    }

    return StringView(path.Data() + start, path.ByteCount() - start);
}

// 색인에 있는 에셋의 이름이다(없으면 빈다).
void AssetNameOf(const AssetIndex& index, AssetId asset, String& out) noexcept {
    if (auto entry = index.FindById(asset); entry) {
        (void)out.TryAssign(LastNameOf(entry.Value()->path.View()));
    }
}

// Outliner가 보이는 이름과 같다(label이 비면 형 이름).
void ActorNameOf(World& world, ObjectHandle actor, String& out) noexcept {
    (void)world.With<Actor>(actor,
                            [&out](Actor& value) noexcept { return out.TryAssign(value.Label()); });
    if (!out.IsEmpty()) {
        return;
    }

    if (auto lease = world.Objects().AcquireType(world.Access(), actor)) {
        const auto& schema = lease.Value().Schema();
        const Span<const char> type = schema.toolName.IsEmpty() ? schema.name : schema.toolName;
        (void)out.TryAssign(StringView(type.Data(), type.Size()));
    }
}

// 묶지 못한 새 prefab을 없앤다. 앞에서 패키지를 닫아 두어야 한다.
void DropNewPrefab(Allocator& allocator, EditorAssetSession& assets,
                   const AssetOperationReport& created) noexcept {
    // 만든 단계를 기록했으면 그 단계를 되돌린다. 그러면 기록에 아무것도 남지 않는다.
    AssetOperationReport report(allocator);
    const Result<void> dropped =
        created.recorded
            ? assets.RevertGroupStep(report)
            : assets.Delete(created.path.View(), AssetDeleteMode::ForceDiscardChanges, report);
    if (!dropped) {
        Log::Error(LogLevelMeshBatchingEditor,
                   "The empty prefab '{Path}' could not be removed after batching failed ({Error}, "
                   "{Diagnostic})",
                   created.path.View(), ErrorCodeName(dropped.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
    }
}

ErrorCode ErrorOfCommand(const CommandResult& result) noexcept {
    if (result.error != ErrorCode::None) {
        return result.error;
    }

    return result.status == CommandStatus::Conflict ? ErrorCode::Busy : ErrorCode::InvalidArgument;
}

} // namespace

MeshBatchJobs::MeshBatchJobs(Allocator& allocator, const MeshBatchJobArgs& args) noexcept
    : allocator_(allocator), assets_(*args.assets), settings_(args.settings),
      progress_(args.progress) {
}

bool MeshBatchJobs::Enter(StringView name, MeshBatchSummary& out) noexcept {
    if (out.cancelled) {
        return false;
    }

    out.cancelled = progress_ != nullptr && !progress_->Enter(name);
    return !out.cancelled;
}

void MeshBatchJobs::Leave() noexcept {
    if (progress_ != nullptr) {
        progress_->Leave();
    }
}

bool MeshBatchJobs::Save(AssetId level, AssetId prefab, StringView name, bool force,
                         MeshBatchSummary& out) noexcept {
    LevelMeshBatchInput input;
    input.sourceLevel = level;
    input.prefab = prefab;
    input.types = &assets_.Types();
    input.names = &assets_.Names();
    input.settings = settings_;
    input.context = EditorBatchingContext;
    input.force = force;
    MeshBatchReport report(allocator_);
    AssetDiagnostic failure;
    OpenedPackages opened(allocator_, assets_.Packages());
    Result<void> saved = opened.Begin();
    if (saved) {
        auto scope = assets_.BeginWrite();
        saved = scope ? SaveLevelMeshBatch(allocator_, assets_.Packages(), scope.Value().Lock(),
                                           input, report, &failure)
                      : Result<void>::Failure(scope.Error());
    }

    opened.Close(name);
    if (saved) {
        out.Add(report);
        return true;
    }

    Log::Error(LogLevelMeshBatchingEditor,
               "The mesh batch '{Name}' could not be made ({Error}, {Diagnostic})", name,
               ErrorCodeName(saved.Error()), AssetDiagnosticName(failure.code));
    out.AddFailure(name, saved.Error(), failure.code, report.hasNothingToBatch);
    return false;
}

AssetId MeshBatchJobs::Create(AssetId level, StringView path, MeshBatchSummary& out) noexcept {
    const StringView name = LastNameOf(path);
    if (!Enter(name, out)) {
        return AssetId{};
    }

    // 만들기와 묶기 사이에 다른 프로세스가 끼지 않게 구간 하나로 한다.
    AssetOperationReport report(allocator_);
    auto scope = assets_.BeginWrite();
    auto group = assets_.BeginGroup();
    Result<void> created = !scope   ? Result<void>::Failure(scope.Error())
                           : !group ? Result<void>::Failure(group.Error())
                                    : Result<void>::Success();
    if (created) {
        created = assets_.CreateAsset(path, GeneratedType<PrefabAsset>::Id(),
                                      AssetCreateInitializer{}, report, AssetNameChoice::Exact);
    }

    AssetId made;
    if (!created) {
        Log::Error(LogLevelMeshBatchingEditor,
                   "The mesh batch prefab '{Path}' could not be created ({Error}, {Diagnostic})",
                   path, ErrorCodeName(created.Error()),
                   AssetDiagnosticName(report.diagnostic.code));
        out.AddFailure(name, created.Error(), report.diagnostic.code);
    } else if (Save(level, report.id, name, false, out)) {
        made = report.id;
        (void)out.created.TryAssign(name);
        Log::Info(LogLevelMeshBatchingEditor, "Created the mesh batch prefab '{Path}'",
                  report.path.View());
    } else {
        DropNewPrefab(allocator_, assets_, report);
    }

    Leave();
    return made;
}

void MeshBatchJobs::UpdatePrefabs(Span<const AssetId> prefabs, bool force,
                                  MeshBatchSummary& out) noexcept {
    for (const AssetId& prefab : prefabs) {
        String name(allocator_);
        AssetNameOf(assets_.Service().Index(), prefab, name);
        if (!Enter(name.View(), out)) {
            return;
        }

        const AssetId level = FindMeshBatchSource(assets_.Service().Index(), prefab);
        if (level.IsNull()) {
            Log::Error(LogLevelMeshBatchingEditor, "Prefab '{Name}' ({Id}) is not a mesh batch",
                       name.View(), prefab.value);
            out.AddFailure(name.View(), ErrorCode::NotFound);
        } else {
            (void)Save(level, prefab, name.View(), force, out);
        }

        Leave();
    }
}

void MeshBatchJobs::RebuildActor(const ComponentEditTarget& target, ObjectHandle actor,
                                 StringView name, bool force, MeshBatchSummary& out) noexcept {
    MeshBatchReport report(allocator_);
    AssetDiagnostic failure;
    OpenedPackages opened(allocator_, assets_.Packages());
    if (auto begun = opened.Begin(); !begun) {
        out.AddFailure(name, begun.Error());
        return;
    }

    MeshBatchRebuildInput input;
    input.packages = &assets_.Packages();
    input.names = &assets_.Names();
    input.settings = settings_;
    input.context = EditorBatchingContext;
    input.force = force;
    const CommandResult rebuilt = MeshBatchActions::Rebuild(target, target.document->Revision(),
                                                            actor, input, report, &failure);
    opened.Close(name);
    if (rebuilt.IsSuccess()) {
        out.Add(report);
        return;
    }

    const ErrorCode error = ErrorOfCommand(rebuilt);
    Log::Error(LogLevelMeshBatchingEditor,
               "The mesh batch actor '{Name}' could not be rebuilt ({Issue}, {Error}, "
               "{Diagnostic})",
               name, CommandIssueName(rebuilt.issue), ErrorCodeName(error),
               AssetDiagnosticName(failure.code));
    out.AddFailure(name, error, failure.code, report.hasNothingToBatch);
}

void MeshBatchJobs::RebuildActors(const ComponentEditTarget& target,
                                  Span<const ObjectHandle> actors, bool force,
                                  MeshBatchSummary& out) noexcept {
    if (!target.IsValid()) {
        out.AddFailure(StringView(), ErrorCode::InvalidArgument);
        return;
    }

    for (const ObjectHandle actor : actors) {
        String name(allocator_);
        ActorNameOf(*target.world, actor, name);
        if (!Enter(name.View(), out)) {
            return;
        }

        RebuildActor(target, actor, name.View(), force, out);
        Leave();
    }
}

bool IsMeshBatchActor(World& world, ObjectHandle actor) noexcept {
    if (actor.IsNull() || !world.HasActor(actor) || world.IsPendingDestroy(actor)) {
        return false;
    }

    auto type = world.Objects().AcquireType(world.Access(), actor);
    auto origin = world.Objects().GetOrigin(world.Access(), actor);
    return type && origin && type.Value().IsNativeA(NativeTypeKey<LevelMeshBatchActor>()) &&
           origin.Value() != ObjectOrigin::PrefabNode && !IsPlacedPrefabObject(world, actor);
}

Result<void> CollectMeshBatchActors(World& world, Array<ObjectHandle>& out) noexcept {
    Result<void> collected = Result<void>::Success();
    world.ForEachActor([&](ObjectHandle actor) noexcept {
        if (collected && IsMeshBatchActor(world, actor)) {
            collected = out.TryPushBack(actor);
        }
    });
    return collected;
}

Result<void> CollectUsedMeshBatches(Allocator& allocator, const AssetIndex& index, AssetId level,
                                    Array<AssetId>& out) noexcept {
    if (!index.FindById(level)) {
        return Result<void>::Success();
    }

    constexpr uint32 PlacedKinds = DependencyKindBit(PackageDependencyKind::Hard) |
                                   DependencyKindBit(PackageDependencyKind::Soft);
    Array<const PackageDependencyEntry*> dependencies(allocator);
    if (auto found = index.Dependencies(level, PlacedKinds, dependencies); !found) {
        return found;
    }

    for (const PackageDependencyEntry* dependency : dependencies) {
        const AssetId asset = dependency->asset;
        if (FindMeshBatchSource(index, asset).IsNull() || out.Contains(asset)) {
            continue;
        }

        if (auto added = out.TryPushBack(asset); !added) {
            return added;
        }
    }

    return Result<void>::Success();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
