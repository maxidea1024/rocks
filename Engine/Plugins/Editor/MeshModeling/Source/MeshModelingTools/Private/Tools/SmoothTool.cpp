#include "../MeshSettingsOperation.h"
#include "SmoothTool.h"

#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/Tools/SmoothToolSettings.generated.h>
#include <MeshModelingTools/Tools/SmoothToolSettings.h>
#include <MeshOperations/DiffuseMesh.h>
#include <MeshOperations/SmoothMesh.h>
#include <MeshOperations/SmoothMeshImplicit.h>

namespace rocks::editor {

Result<UniquePtr<MeshOperation>> SmoothTool::MakeOperation(MeshToolContext& context) noexcept {
    auto borrowed = context.ReadSettings<SmoothToolSettings>();
    auto read =
        borrowed ? borrowed.Value().Get() : Result<SmoothToolSettings*>::Failure(borrowed.Error());
    if (!read) {
        return Result<UniquePtr<MeshOperation>>::Failure(read.Error());
    }

    const SmoothToolSettings& settings = *read.Value();
    Allocator& allocator = context.GetAllocator();
    switch (settings.type) {
    case SmoothToolType::FastIterative:
        return MeshSettingsOperation<&SmoothMesh, MeshSmoothSettings>::Make(
            allocator, {.strength = settings.iterativeStrength,
                        .steps = static_cast<uint32>(settings.iterativeSteps),
                        .smoothBoundary = settings.smoothBoundary});
    case SmoothToolType::FastImplicit:
        return MeshSettingsOperation<&SmoothMeshImplicit, MeshImplicitSmoothSettings>::Make(
            allocator, {.smoothness = settings.smoothness,
                        .preserveUvs = settings.implicitPreserveUvs,
                        .volumeCorrection = settings.volumeCorrection});
    case SmoothToolType::IterativeDiffusion:
        return MeshSettingsOperation<&DiffuseMesh, MeshDiffusionSettings>::Make(
            allocator, {.strength = settings.diffusionStrength,
                        .steps = static_cast<uint32>(settings.diffusionSteps),
                        .preserveUvs = settings.diffusionPreserveUvs});
    }

    return Result<UniquePtr<MeshOperation>>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::editor
