#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothPaintMesh.h"

#include <Core/Move.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightMap.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingLod.h>

namespace rocks::editor {

Result<void> ClothPaintMesh::Assign(const ClothingLod& lod, const ClothWeightMap& mask) noexcept {
    if (mask.values.Size() != lod.simMesh.positions.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = positions_.GetAllocator();
    Array<Vec3> positions(allocator);
    Array<uint32> indices(allocator);
    Array<float> values(allocator);
    ClothPaintTopology topology(allocator);
    auto copied = positions.TryAppend(lod.simMesh.positions.View());
    if (copied) {
        copied = indices.TryAppend(lod.simMesh.indices.View());
    }

    if (copied) {
        copied = values.TryAppend(mask.values.View());
    }

    if (copied) {
        copied = topology.Build(indices.View(), static_cast<uint32>(positions.Size()));
    }

    if (!copied) {
        return copied;
    }

    positions_ = Move(positions);
    indices_ = Move(indices);
    values_ = Move(values);
    topology_ = Move(topology);
    return Result<void>::Success();
}

void ClothPaintMesh::Clear() noexcept {
    Allocator& allocator = positions_.GetAllocator();
    positions_ = Array<Vec3>(allocator);
    indices_ = Array<uint32>(allocator);
    values_ = Array<float>(allocator);
    topology_ = ClothPaintTopology(allocator);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
