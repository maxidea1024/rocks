#include "PolyteVoxelSource.h"

#include <Core/Math/MathUtility.h>

namespace rocks::polyte_build {

Result<void> VoxelSource::Build(const WorkMesh& work) noexcept {
    work_ = &work;
    return bvh_.Build(work.positions.View(), work.indices.View());
}

SurfacePoint VoxelSource::PointAt(uint32 triangle, const Vec3d& position) const noexcept {
    const uint32* corners = &work_->indices[usize{triangle} * 3];
    const Vec3d a(work_->positions[corners[0]]);
    const Vec3d ab = Vec3d(work_->positions[corners[1]]) - a;
    const Vec3d ac = Vec3d(work_->positions[corners[2]]) - a;
    const Vec3d normal = Cross(ab, ac);
    const Vec3d offset = position - a;
    const double area = normal.LengthSquared();
    SurfacePoint point;
    point.triangle = triangle;
    if (area > 0.0) {
        // 모서리에 맞은 광선은 반올림으로 조금 밖일 수 있다.
        point.second = math::Clamp(Dot(Cross(offset, ac), normal) / area, 0.0, 1.0);
        point.third = math::Clamp(Dot(Cross(ab, offset), normal) / area, 0.0, 1.0 - point.second);
    }

    return point;
}

Vec3d VoxelSource::NormalAt(const SurfacePoint& point) const noexcept {
    const uint32* corners = &work_->indices[usize{point.triangle} * 3];
    const usize stride = work_->format.Stride();
    const double weights[3] = {1.0 - point.second - point.third, point.second, point.third};
    Vec3d normal{};
    for (uint32 corner = 0; corner < 3; ++corner) {
        const float* values = &work_->attributes[corners[corner] * stride];
        normal +=
            Vec3d(values[PolyteVertexFormat::NormalAt], values[PolyteVertexFormat::NormalAt + 1],
                  values[PolyteVertexFormat::NormalAt + 2]) *
            weights[corner];
    }

    double length = normal.Length();
    if (!(length > 1.0e-6)) {
        const Vec3d a(work_->positions[corners[0]]);
        normal =
            Cross(Vec3d(work_->positions[corners[2]]) - a, Vec3d(work_->positions[corners[1]]) - a);
        length = normal.Length();
    }

    return length > 0.0 ? normal / length : Vec3d::UnitZ();
}

} // namespace rocks::polyte_build
