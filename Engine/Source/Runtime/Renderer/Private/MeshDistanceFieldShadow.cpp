#include <Renderer/MeshDistanceFieldShadow.h>

#include <Core/Math/MathUtility.h>
#include <Shared/DistanceFieldSceneLayout.h>

#include "DistanceFieldRayInterval.h"

namespace rocks::render {

namespace {

// 셰이더(DistanceField/DistanceFieldShadowTrace.rsh)와 같은 값이다.
constexpr uint32 MeshFieldShadowSteps = 64;
constexpr double MeshFieldShadowMinStep = 1.0 / (4.0 * 64.0);
constexpr double MeshFieldShadowMinSelfDistance = 1.0e-4;

Vec3d MeshFieldShadowVolumeRay(Span<const shader::ShaderFloat4> objectRow,
                               const Vec3d& direction) noexcept {
    const auto along = [&](uint32 row) noexcept {
        const shader::ShaderFloat4& column = objectRow[DistanceFieldObjectWorldToVolume + row];
        return Dot(Vec3d(column.x, column.y, column.z), direction);
    };
    return Vec3d(along(0), along(1), along(2));
}

} // namespace

double TraceDistanceFieldObjectShadow(Span<const shader::ShaderFloat4> objectRow,
                                      Span<const MeshDistanceFieldMipBytes> mips,
                                      uint32 residentMips, const Vec3d& start,
                                      const Vec3d& direction, double maxDistance) noexcept {
    const uint32 count = static_cast<uint32>(mips.Size());
    const uint32 resident = math::Min(residentMips, count);
    if (resident == 0) {
        return 1.0;
    }

    const Vec3d volumeStart = DistanceFieldVolumePosition(objectRow, start);
    const Vec3d volumeRay = MeshFieldShadowVolumeRay(objectRow, direction);
    const double volumePerWorld = volumeRay.Length();
    const Vec3d volumeDirection = volumeRay * (1.0 / volumePerWorld);
    const shader::ShaderFloat4& extentRow = objectRow[DistanceFieldObjectVolumeExtent];
    const Vec3d extent(extentRow.x, extentRow.y, extentRow.z);
    const detail::DistanceFieldRayInterval interval = detail::DistanceFieldBoxInterval(
        volumeStart, volumeDirection, extent, maxDistance * volumePerWorld);
    if (!(interval.enter < interval.leave)) {
        return 1.0;
    }

    // 거친 mip일수록 표면을 더 넓힌다. 자기 그림자 거리는 가장 큰 배율로 옮긴다.
    const MeshDistanceFieldMipBytes& mip = mips[count - resident];
    const double expand = math::Abs(static_cast<double>(extentRow.w)) *
                          static_cast<double>(1u << (DistanceFieldAssetMips - resident));
    const shader::ShaderFloat4& scale = objectRow[DistanceFieldObjectVolumeScale];
    const double largestScale =
        static_cast<double>(math::Max(scale.x, math::Max(scale.y, scale.z)));
    const double selfShadow =
        math::Max(static_cast<double>(objectRow[DistanceFieldObjectDrawDistance].w) / largestScale,
                  MeshFieldShadowMinSelfDistance);
    double visibility = 1.0;
    double time = interval.enter;
    uint32 step = 0;
    while (step < MeshFieldShadowSteps) {
        const Vec3d position = volumeStart + volumeDirection * time;
        const Vec3d clamped(math::Clamp(position.x, -extent.x, extent.x),
                            math::Clamp(position.y, -extent.y, extent.y),
                            math::Clamp(position.z, -extent.z, extent.z));
        const double widened =
            expand * math::Clamp(time / math::Max(2.0 * expand, 1.0e-12), 0.0, 1.0);
        const double surface =
            SampleMeshDistanceField(mip, clamped) + (clamped - position).Length() - widened;
        const double selfVisibility = 1.0 - math::Clamp(time / selfShadow, 0.0, 1.0);
        visibility = math::Min(visibility, surface > 0.0 ? 1.0 : selfVisibility);
        time += math::Max(math::Abs(surface), MeshFieldShadowMinStep);
        if (visibility < DistanceFieldShadowMinimum || time > interval.leave) {
            break;
        }

        ++step;
    }

    // 걸음을 다 쓸수록 어둡다.
    return math::Min(visibility, 1.0 - static_cast<double>(step) / MeshFieldShadowSteps);
}

} // namespace rocks::render
