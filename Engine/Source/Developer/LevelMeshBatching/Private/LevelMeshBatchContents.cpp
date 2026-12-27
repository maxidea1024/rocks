#include <LevelMeshBatching/LevelMeshBatchContents.h>

#include "MeshBatchActor.h"
#include "MeshBatchLog.h"
#include "MeshBatchReading.h"
#include "MeshBatchSources.h"

#include <Core/Diagnostics/Log.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.generated.h>
#include <WorldIntegration/Components/InstancedStaticMeshComponent.h>

namespace rocks {

LevelMeshBatchContents::LevelMeshBatchContents(Allocator& allocator) noexcept
    : allocator_(allocator) {
}

LevelMeshBatchContents::~LevelMeshBatchContents() noexcept = default;

usize LevelMeshBatchContents::Count() const noexcept {
    return batches_ ? batches_->batches.Size() : 0;
}

Guid LevelMeshBatchContents::Key() const noexcept {
    return batches_ ? batches_->key : Guid{};
}

StringView LevelMeshBatchContents::Name(usize index) const noexcept {
    return batches_->batches[index].name.View();
}

Result<void> LevelMeshBatchContents::Stage(ConstructionContext& context, ObjectHandle staged,
                                           usize index) const noexcept {
    return mesh_batch::ApplyBatchRecord(allocator_, context, staged, batches_->batches[index]);
}

Result<void> LevelMeshBatchContents::Fill(World& world, ObjectHandle component,
                                          usize index) const noexcept {
    return mesh_batch::FillBatchInstances(world, component, batches_->batches[index]);
}

Result<void> ReadLevelMeshBatch(Allocator& allocator, EditorPackageSet& packages,
                                const LevelMeshBatchSource& source, LevelMeshBatchContents& out,
                                MeshBatchReport& report, AssetDiagnostic* failure) noexcept {
    using namespace mesh_batch;
    out.batches_.Reset();
    ClearReport(report);
    if (failure != nullptr) {
        *failure = AssetDiagnostic{};
    }

    if (source.sourceLevel.IsNull() || source.types == nullptr || source.names == nullptr) {
        Log::Error(LogMeshBatch, "Batching a level needs a source level and type tables");
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const BatchingWorldInput input{&packages, source.types, source.names, source.settings,
                                   source.context};
    EditorLevelWorld world(allocator);
    if (auto opened = OpenBatchingWorld(input, world); !opened) {
        return opened;
    }

    auto batches = UniquePtr<MeshBatchSet>::TryMake(allocator, allocator);
    if (!batches) {
        return Result<void>::Failure(batches.Error());
    }

    if (auto read = ReadBatches(allocator, world, source.sourceLevel, source.containingLevel,
                                *batches.Value(), report, failure);
        !read) {
        return read;
    }

    if (batches.Value()->batches.IsEmpty()) {
        Log::Error(LogMeshBatch, "Level {Level} has no static meshes that can be batched",
                   source.sourceLevel.value);
        report.hasNothingToBatch = true;
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    out.batches_ = Move(batches.Value());
    return Result<void>::Success();
}

Result<bool> IsBakedMeshBatchComponent(Allocator& allocator, World& world,
                                       ObjectHandle component) noexcept {
    auto type = world.Objects().AcquireType(world.Access(), component);
    if (!type) {
        return Result<bool>::Failure(type.Error());
    }

    if (type.Value().Schema().id != GeneratedType<InstancedStaticMeshComponent>::Id()) {
        return Result<bool>::Success(false);
    }

    String name(allocator);
    if (auto named = world.Objects().GetName(world.Access(), component, name); !named) {
        return Result<bool>::Failure(named.Error());
    }

    return Result<bool>::Success(name.View().StartsWith(mesh_batch::BatchNamePrefix));
}

} // namespace rocks
