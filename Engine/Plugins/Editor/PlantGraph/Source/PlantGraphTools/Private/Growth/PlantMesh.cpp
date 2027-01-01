#include <Core/Math/MathUtility.h>
#include <PlantGraphTools/Growth/PlantMesh.h>

namespace rocks::plant {

namespace {

constexpr usize MeshTriangleCorners = 3;

} // namespace

Result<void> PlantMesh::Build(Span<const Vec3> positions, Span<const uint32> indices) noexcept {
    auto filled = Fill(positions, indices);
    if (!filled) {
        positions_.Clear();
        indices_.Clear();
        min_ = Vec3();
        max_ = Vec3();
        // 빈 목록은 할당하지 않으므로 실패하지 않는다.
        (void)tree_.Build({}, {});
    }

    return filled;
}

Result<void> PlantMesh::Fill(Span<const Vec3> positions, Span<const uint32> indices) noexcept {
    positions_.Clear();
    indices_.Clear();
    min_ = Vec3();
    max_ = Vec3();
    if (indices.Size() % MeshTriangleCorners != 0) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    for (usize corner = 0; corner < indices.Size(); ++corner) {
        const uint32 index = indices[corner];
        if (index >= positions.Size() || !positions[index].IsFinite()) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }

        const Vec3& position = positions[index];
        min_ = corner == 0 ? position
                           : Vec3(math::Min(min_.x, position.x), math::Min(min_.y, position.y),
                                  math::Min(min_.z, position.z));
        max_ = corner == 0 ? position
                           : Vec3(math::Max(max_.x, position.x), math::Max(max_.y, position.y),
                                  math::Max(max_.z, position.z));
    }

    if (auto copied = positions_.TryAppend(positions); !copied) {
        return copied;
    }

    if (auto copied = indices_.TryAppend(indices); !copied) {
        return copied;
    }

    return tree_.Build(positions, indices);
}

Vec3d PlantMesh::FacingOf(uint32 triangle) const noexcept {
    const uint32* corners = indices_.Data() + triangle * MeshTriangleCorners;
    const Vec3d a(positions_[corners[0]]);
    const Vec3d b(positions_[corners[1]]);
    const Vec3d c(positions_[corners[2]]);
    return Cross(c - a, b - a);
}

} // namespace rocks::plant
