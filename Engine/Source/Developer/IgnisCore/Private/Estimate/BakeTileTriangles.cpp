#include <IgnisCore/Estimate/BakeTileTriangles.h>

#include <Base/NumericLimits.h>
#include <IgnisCore/Backend/BakeWorkUnit.h>
#include <IgnisCore/Estimate/DeterministicBody.h>

#include "BakeTexelRange.h"
#include "BakeTexelTriangleReader.h"

namespace rocks::ignis {

namespace BakeTileTriangles_cpp {

// 삼각형 상자가 닿는 tile마다 action(tile 번호)을 부른다.
template <typename Action>
void ForEachTile(const BakeTexelTriangleReader& reader, uint32 triangle, uint32 resolution,
                 uint32 tilesPerRow, const Action& action) noexcept {
    BakeTexelTriangle texels;
    if (!reader.Read(triangle, texels)) {
        return;
    }

    const BakeTexelRange range = BakeTexelRangeOf(texels, resolution);
    if (range.minX >= range.endX || range.minY >= range.endY) {
        return;
    }

    for (uint32 y = range.minY / BakeTileSize; y <= (range.endY - 1) / BakeTileSize; ++y) {
        for (uint32 x = range.minX / BakeTileSize; x <= (range.endX - 1) / BakeTileSize; ++x) {
            action(static_cast<usize>(y) * tilesPerRow + x);
        }
    }
}

} // namespace BakeTileTriangles_cpp

Result<BakeTileTriangles> BakeTileTriangles::TryMake(const BakeScene& scene, uint32 allocation,
                                                     Allocator& allocator) noexcept {
    BakeTileTriangles out(allocator);
    ErrorCode error = ErrorCode::None;
    RunDeterministicBody([&]() noexcept { error = out.Fill(scene, allocation); });
    return error == ErrorCode::None
               ? Result<BakeTileTriangles>::Success(static_cast<BakeTileTriangles&&>(out))
               : Result<BakeTileTriangles>::Failure(error);
}

ErrorCode BakeTileTriangles::Fill(const BakeScene& scene, uint32 allocation) noexcept {
    using namespace BakeTileTriangles_cpp;
    if (allocation >= scene.allocations.Size()) {
        return ErrorCode::InvalidArgument;
    }

    const uint32 resolution = scene.allocations[allocation].resolution;
    const BakeInstance& instance = scene.instances[scene.allocations[allocation].instance];
    const BakeMesh& mesh = scene.meshes[instance.mesh];
    if (mesh.lightmapUvs.Size() != mesh.positions.Size() || resolution == 0) {
        return ErrorCode::InvalidArgument;
    }

    allocation_ = allocation;
    tilesPerRow_ = (resolution - 1) / BakeTileSize + 1;
    const usize tileCount = static_cast<usize>(tilesPerRow_) * tilesPerRow_;
    if (!first_.TryResize(tileCount + 1)) {
        return ErrorCode::OutOfMemory;
    }

    // 칸마다 세어 시작을 정한 뒤, 같은 순서로 한 번 더 돌며 담는다.
    const BakeTexelTriangleReader reader(mesh, instance, resolution);
    uint64 total = 0;
    for (uint32 triangle = 0; triangle < reader.TriangleCount(); ++triangle) {
        ForEachTile(reader, triangle, resolution, tilesPerRow_, [&](usize tile) noexcept {
            ++first_[tile + 1];
            ++total;
        });
        if (total > NumericLimits<uint32>::Max()) {
            return ErrorCode::CapacityExceeded;
        }
    }

    for (usize tile = 0; tile < tileCount; ++tile) {
        first_[tile + 1] += first_[tile];
    }

    Array<uint32> next(first_.GetAllocator());
    if (!triangles_.TryResize(static_cast<usize>(total)) || !next.TryAppend(first_.View())) {
        return ErrorCode::OutOfMemory;
    }

    for (uint32 triangle = 0; triangle < reader.TriangleCount(); ++triangle) {
        ForEachTile(reader, triangle, resolution, tilesPerRow_, [&](usize tile) noexcept {
            triangles_[next[tile]] = triangle;
            ++next[tile];
        });
    }

    return ErrorCode::None;
}

Span<const uint32> BakeTileTriangles::In(const BakeTexelRect& rect) const noexcept {
    const usize tile =
        static_cast<usize>(rect.y / BakeTileSize) * tilesPerRow_ + rect.x / BakeTileSize;
    return Span<const uint32>(triangles_.Data() + first_[tile], first_[tile + 1] - first_[tile]);
}

} // namespace rocks::ignis
