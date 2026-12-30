#include <LevelMeshBatching/LevelMeshBatch.h>

#include "MeshBatchActor.h"
#include "MeshBatchLog.h"
#include "MeshBatchReading.h"

#include <ContentHashing/DeriveGuid.h>
#include <Core/Diagnostics/Log.h>
#include <PrefabEditor/PrefabEditing.h>
#include <WorldBodyEditor/WorldBodyReferences.h>

namespace rocks {

namespace {

using namespace mesh_batch;

// 처음 묶은 prefab의 root Actor 노드 번호의 도메인이다(MB2a).
constexpr StringView RootNodeDomain = "Rocks.LevelMeshBatching.Root.v1";

// value의 에셋은 있는데 안쪽 객체가 없는지다. 저장은 이런 대상을 Soft 의존으로 남긴다.
bool IsInnerObjectLost(EditorPackageSet& packages, const SoftObjectRef<>& value) noexcept {
    if (value.objectPath.ByteCount() == 0) {
        return false;
    }

    ObjectHandle package{};
    if (const EditorPackageInfo* info = packages.Find(value.asset)) {
        package = info->package;
    } else {
        auto opened = packages.Open(value.asset);
        if (!opened) {
            return false;
        }

        package = opened.Value();
    }

    auto object =
        packages.Registry().FindObject(packages.Access(), package, value.objectPath.View());
    return !object && object.Error() == ErrorCode::NotFound;
}

// 저장된 의존 목록이 지금 다시 저장한 것과 같은지다. 저장할 때 없던 에셋은 Soft 의존으로 남는다. 그
// 뒤 에셋이 생기면 Hard여야 하므로 쿠킹이 다시 저장하라며 실패한다. 판정하지 못하면 거짓이다. 다시
// 저장하는 쪽이 그 오류를 알린다.
bool AreDependenciesCurrent(Allocator& allocator, EditorPackageSet& packages, AssetId prefab,
                            Span<const WorldBodySoftUse> uses) noexcept {
    const AssetIndex* index = packages.Index();
    if (index == nullptr) {
        return false;
    }

    auto entry = index->FindById(prefab);
    Array<WorldBodyReferenceRow> rows(allocator);
    if (!entry ||
        !ClassifyWorldBodyReferences(allocator, *index, uses, PrefabReferenceRules(prefab), rows)) {
        return false;
    }

    for (const WorldBodyReferenceRow& row : rows) {
        if (row.kind == WorldBodyReferenceKind::None ||
            row.issue == WorldBodyReferenceIssue::Missing) {
            continue;
        }

        bool isListed = false;
        bool isHard = false;
        for (const PackageDependencyEntry& dependency : entry.Value()->dependencies) {
            if (dependency.asset == row.value.asset) {
                isListed = true;
                isHard = isHard || dependency.kind == PackageDependencyKind::Hard;
            }
        }

        const bool isCurrent = row.kind == WorldBodyReferenceKind::Hard
                                   ? isHard || (isListed && IsInnerObjectLost(packages, row.value))
                                   : isListed;
        if (!isCurrent) {
            return false;
        }
    }

    return true;
}

// 저장된 묶음이 지금 원본의 것과 같은지다. 저장하지 못한 새 prefab은 내용이 같아도 아니다.
bool MatchesStored(Allocator& allocator, EditorPackageSet& packages,
                   const LevelMeshBatchInput& input, const StoredBatch& stored,
                   const MeshBatchSet& batches) noexcept {
    const EditorPackageInfo* info = packages.Find(input.prefab);
    return stored.exists && info != nullptr && !info->dirty && !batches.batches.IsEmpty() &&
           stored.sourceLevel == input.sourceLevel && stored.key == batches.key &&
           AreDependenciesCurrent(allocator, packages, input.prefab, stored.uses.View());
}

// 원본을 읽어 나눈 결과다. 임시 World는 결과 Actor를 만들 곳이기도 하다.
struct PreparedBatch {
    explicit PreparedBatch(Allocator& allocator) noexcept
        : world(allocator), stored(allocator), batches(allocator) {
    }

    EditorLevelWorld world;
    StoredBatch stored;
    MeshBatchSet batches;
};

Result<void> PrepareBatch(Allocator& allocator, EditorPackageSet& packages,
                          const LevelMeshBatchInput& input, PreparedBatch& out,
                          MeshBatchReport& report, AssetDiagnostic* failure) noexcept {
    if (input.sourceLevel.IsNull() || input.prefab.IsNull() || input.types == nullptr ||
        input.names == nullptr) {
        Log::Error(LogMeshBatch, "Batching a level needs a source level, a prefab and type tables");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BatchingWorldInput world{&packages, input.types, input.names, input.settings,
                                   input.context};
    if (auto opened = OpenBatchingWorld(world, out.world); !opened) {
        return opened;
    }

    // 결과를 둘 수 없는 prefab이면 레벨을 열기 전에 끝낸다.
    if (auto read =
            ReadStoredBatch(allocator, packages, out.world, input.prefab, out.stored, failure);
        !read) {
        return read;
    }

    return ReadBatches(allocator, out.world, input.sourceLevel, AssetId{}, out.batches, report,
                       failure);
}

// 저장이 묻는 컴포넌트의 노드 번호다.
struct BatchNodes {
    const BuiltBatch* built = nullptr;
    const MeshBatchSet* batches = nullptr;

    static Result<Guid> Find(ObjectHandle node, void* user) noexcept {
        const BatchNodes& self = *static_cast<const BatchNodes*>(user);
        for (usize index = 0; index < self.built->components.Size(); ++index) {
            if (self.built->components[index] == node) {
                return Result<Guid>::Success(self.batches->batches[index].node);
            }
        }

        return Result<Guid>::Failure(ErrorCode::NotFound);
    }
};

} // namespace

Result<void> SaveLevelMeshBatch(Allocator& allocator, EditorPackageSet& packages,
                                const AssetDatabaseLock& lock, const LevelMeshBatchInput& input,
                                MeshBatchReport& out, AssetDiagnostic* failure) noexcept {
    ClearReport(out);
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    // 아직 파일이 없는 새 prefab은 늘 dirty다. 그 내용은 ReadStoredBatch가 본다.
    if (const EditorPackageInfo* info = packages.Find(input.prefab);
        info != nullptr && info->dirty && !info->unsaved) {
        Log::Error(LogMeshBatch,
                   "Prefab {Prefab} has unsaved changes; save or discard them before batching",
                   input.prefab.value);
        return Result<void>::Failure(ErrorCode::Busy);
    }

    PreparedBatch prepared(allocator);
    if (auto ready = PrepareBatch(allocator, packages, input, prepared, out, failure); !ready) {
        return ready;
    }

    if (prepared.batches.batches.IsEmpty()) {
        Log::Error(LogMeshBatch, "Level {Level} has no static meshes that can be batched",
                   input.sourceLevel.value);
        out.hasNothingToBatch = true;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    if (!input.force &&
        MatchesStored(allocator, packages, input, prepared.stored, prepared.batches)) {
        out.isUpToDate = true;
        return Result<void>::Success();
    }

    World& world = prepared.world.Get();
    const GuidByteArray prefab = GuidBytes(input.prefab.value);
    const Span<const uint8> parts[] = {prefab.View()};
    const Guid entity =
        prepared.stored.exists ? prepared.stored.entity : DeriveGuid(RootNodeDomain, parts);
    BuiltBatch built(allocator);
    auto made = BuildBatchActor(allocator, world, prepared.batches, prepared.stored, entity,
                                input.sourceLevel, built);
    if (made) {
        made = world.Settle();
    }

    if (!made) {
        Log::Error(LogMeshBatch, "The batched meshes of level {Level} could not be built: {Error}",
                   input.sourceLevel.value, ErrorCodeName(made.Error()));
        return made;
    }

    BatchNodes nodes{&built, &prepared.batches};
    PrefabNodeGuids guids;
    guids.nodeGuid = &BatchNodes::Find;
    guids.user = &nodes;
    const ObjectHandle roots[] = {built.actor};
    auto saved = SavePrefab(allocator, packages, lock, world, MakePrefabBodySaveInput(roots, guids),
                            input.prefab, failure);
    if (!saved) {
        Log::Error(LogMeshBatch,
                   "Prefab {Prefab} could not be saved with the batched meshes: {Error}",
                   input.prefab.value, ErrorCodeName(saved.Error()));
        return Result<void>::Failure(saved.Error());
    }

    Log::Info(LogMeshBatch,
              "Batched level {Level}: {Instances} instances in {Batches} batches from {Components} "
              "components, {Skipped} left out",
              input.sourceLevel.value, out.instances, out.batches, out.sourceComponents,
              out.skipped.Size());
    return Result<void>::Success();
}

Result<bool> IsLevelMeshBatchCurrent(Allocator& allocator, EditorPackageSet& packages,
                                     const LevelMeshBatchInput& input, MeshBatchReport& out,
                                     AssetDiagnostic* failure) noexcept {
    ClearReport(out);
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    PreparedBatch prepared(allocator);
    if (auto ready = PrepareBatch(allocator, packages, input, prepared, out, failure); !ready) {
        return Result<bool>::Failure(ready.Error());
    }

    out.isUpToDate = MatchesStored(allocator, packages, input, prepared.stored, prepared.batches);
    return Result<bool>::Success(out.isUpToDate);
}

} // namespace rocks
