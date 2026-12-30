#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "ClothPaintMesh.h"

#include <Core/Math/MathUtility.h>
#include <Core/Move.h>
#include <Mesh/SkeletalMesh/Clothing/ClothWeightMap.h>
#include <Mesh/SkeletalMesh/Clothing/ClothingLod.h>

namespace rocks::editor {

namespace {

constexpr uint32 ClothTriangleCorners = 3;

// indices는 검사가 끝난 삼각형 목록이다(ClothPaintTopology::Build).
Result<void> BuildClothFaceEdges(Span<const uint32> indices,
                                 Array<ClothPaintFaceEdge>& out) noexcept {
    if (auto reserved = out.TryReserve(indices.Size()); !reserved) {
        return reserved;
    }

    for (usize corner = 0; corner < indices.Size(); ++corner) {
        const usize first = corner - corner % ClothTriangleCorners;
        const uint32 a = indices[corner];
        const uint32 b = indices[first + (corner + 1) % ClothTriangleCorners];
        if (a == b) {
            continue;
        }

        if (auto pushed =
                out.TryPushBack({.start = math::Min(a, b),
                                 .end = math::Max(a, b),
                                 .triangle = static_cast<uint32>(first) / ClothTriangleCorners});
            !pushed) {
            return pushed;
        }
    }

    out.Sort([](const ClothPaintFaceEdge& a, const ClothPaintFaceEdge& b) noexcept {
        return a.start != b.start ? a.start < b.start
               : a.end != b.end   ? a.end < b.end
                                  : a.triangle < b.triangle;
    });
    return Result<void>::Success();
}

} // namespace

Result<void> ClothPaintMesh::Assign(const ClothingLod& lod, const ClothWeightMap& mask) noexcept {
    if (mask.values.Size() != lod.simMesh.positions.Size()) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    Allocator& allocator = positions_.GetAllocator();
    Array<Vec3> positions(allocator);
    Array<uint32> indices(allocator);
    Array<float> values(allocator);
    Array<ClothPaintFaceEdge> faceEdges(allocator);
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

    if (copied) {
        copied = BuildClothFaceEdges(indices.View(), faceEdges);
    }

    if (!copied) {
        return copied;
    }

    positions_ = Move(positions);
    indices_ = Move(indices);
    values_ = Move(values);
    faceEdges_ = Move(faceEdges);
    topology_ = Move(topology);
    return Result<void>::Success();
}

void ClothPaintMesh::Clear() noexcept {
    Allocator& allocator = positions_.GetAllocator();
    positions_ = Array<Vec3>(allocator);
    indices_ = Array<uint32>(allocator);
    values_ = Array<float>(allocator);
    faceEdges_ = Array<ClothPaintFaceEdge>(allocator);
    topology_ = ClothPaintTopology(allocator);
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
