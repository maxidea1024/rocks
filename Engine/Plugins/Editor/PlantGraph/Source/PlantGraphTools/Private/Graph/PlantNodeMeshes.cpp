#include "PlantNodeMeshes.h"

#include <Core/Move.h>

namespace rocks::plant {

namespace {

PlantGraphProblemKind ProblemOfMesh(ErrorCode error) noexcept {
    switch (error) {
    case ErrorCode::NotReady:
        return PlantGraphProblemKind::MeshLoading;
    case ErrorCode::CapacityExceeded:
        return PlantGraphProblemKind::MeshTooLarge;
    default:
        return PlantGraphProblemKind::BadMesh;
    }
}

} // namespace

Result<void> PlantNodeMeshes::Fail(ErrorCode error) noexcept {
    if (source_.problem != nullptr) {
        *source_.problem = ProblemOfMesh(error);
    }

    return Result<void>::Failure(error);
}

Result<void> PlantNodeMeshes::Take(const SoftObjectRef<StaticMesh>& mesh,
                                   SharedPtr<const PlantSourceMesh>& out) noexcept {
    if (source_.meshes == nullptr) {
        return Fail(ErrorCode::Unsupported);
    }

    auto found = source_.meshes->Find(mesh);
    if (!found) {
        if (found.Error() != ErrorCode::NotReady) {
            return Fail(found.Error());
        }

        isLoading_ = true;
        return Result<void>::Success();
    }

    out = Move(found.Value());
    triangles_ += out->TriangleCount();
    if (triangles_ > PlantNodeTriangleLimit) {
        return Fail(ErrorCode::CapacityExceeded);
    }

    hasher_.Update(Span<const uint8>(out->Hash().bytes));
    return Result<void>::Success();
}

Result<void> PlantNodeMeshes::Finish(ContentHash& out) noexcept {
    if (isLoading_) {
        return Fail(ErrorCode::NotReady);
    }

    out = hasher_.Finish();
    return Result<void>::Success();
}

} // namespace rocks::plant
