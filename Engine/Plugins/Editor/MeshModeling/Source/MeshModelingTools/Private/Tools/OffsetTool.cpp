#include "../MeshSettingsOperation.h"
#include "OffsetTool.h"

#include <MeshModelingTools/MeshToolContext.h>
#include <MeshModelingTools/Tools/OffsetToolSettings.generated.h>
#include <MeshModelingTools/Tools/OffsetToolSettings.h>
#include <MeshOperations/OffsetMesh.h>
#include <MeshOperations/OffsetMeshImplicit.h>

namespace rocks::editor {

Result<UniquePtr<MeshOperation>> OffsetTool::MakeOperation(MeshToolContext& context) noexcept {
    auto borrowed = context.ReadSettings<OffsetToolSettings>();
    auto read =
        borrowed ? borrowed.Value().Get() : Result<OffsetToolSettings*>::Failure(borrowed.Error());
    if (!read) {
        return Result<UniquePtr<MeshOperation>>::Failure(read.Error());
    }

    const OffsetToolSettings& settings = *read.Value();
    Allocator& allocator = context.GetAllocator();
    switch (settings.type) {
    case OffsetToolType::Iterative:
        return MeshSettingsOperation<&OffsetMesh, MeshOffsetSettings>::Make(
            allocator, {.distance = settings.distance,
                        .steps = static_cast<uint32>(settings.steps),
                        .moveBoundary = settings.offsetBoundaries,
                        .smoothing = settings.smoothingPerStep,
                        .reproject = settings.reprojectSmooth,
                        .createShell = settings.createShell});
    case OffsetToolType::Implicit:
        return MeshSettingsOperation<&OffsetMeshImplicit, MeshImplicitOffsetSettings>::Make(
            allocator, {.distance = settings.distance,
                        .smoothness = settings.smoothness,
                        .preserveUvs = settings.preserveUvs});
    }

    return Result<UniquePtr<MeshOperation>>::Failure(ErrorCode::InvalidArgument);
}

} // namespace rocks::editor
