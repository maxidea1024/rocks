#include <MeshTools/Clothing/ClothPaintTopology.h>

namespace rocks {

Result<void> ClothPaintTopology::Build(Span<const uint32> indices, uint32 vertexCount) noexcept {
    if (indices.Size() % 3 != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (const uint32 index : indices) {
        if (index >= vertexCount) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    Allocator& allocator = offsets_.GetAllocator();
    // 정점마다 그 정점을 쓰는 모서리(index 자리)를 자리 순서로 모은다.
    Array<uint32> cornerOffsets(allocator);
    Array<uint32> corners(allocator);
    Array<uint32> cursor(allocator);
    Array<uint32> offsets(allocator);
    Array<uint32> neighbors(allocator);
    // 정점마다 자기를 마지막으로 이웃에 넣은 정점 + 1이다(겹침 검사).
    Array<uint32> seenBy(allocator);
    const usize count = vertexCount;
    if (!cornerOffsets.TryResize(count + 1) || !corners.TryResize(indices.Size()) ||
        !cursor.TryResize(count) || !offsets.TryReserve(count + 1) ||
        !neighbors.TryReserve(indices.Size() * 2) || !seenBy.TryResize(count)) {
        return Result<void>::Failure(ErrorCode::OutOfMemory);
    }

    for (const uint32 index : indices) {
        ++cornerOffsets[index + 1];
    }

    for (usize vertex = 0; vertex < count; ++vertex) {
        cornerOffsets[vertex + 1] += cornerOffsets[vertex];
        cursor[vertex] = cornerOffsets[vertex];
    }

    for (usize corner = 0; corner < indices.Size(); ++corner) {
        corners[cursor[indices[corner]]++] = static_cast<uint32>(corner);
    }

    (void)offsets.TryPushBack(0);
    for (uint32 vertex = 0; vertex < vertexCount; ++vertex) {
        for (uint32 at = cornerOffsets[vertex]; at < cornerOffsets[vertex + 1]; ++at) {
            const uint32 triangle = corners[at] / 3 * 3;
            for (uint32 side = 0; side < 3; ++side) {
                const uint32 other = indices[triangle + side];
                if (other == vertex || seenBy[other] == vertex + 1) {
                    continue;
                }

                seenBy[other] = vertex + 1;
                (void)neighbors.TryPushBack(other);
            }
        }

        (void)offsets.TryPushBack(static_cast<uint32>(neighbors.Size()));
    }

    offsets_ = Move(offsets);
    neighbors_ = Move(neighbors);
    return Result<void>::Success();
}

} // namespace rocks
