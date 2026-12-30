#include <Renderer/MeshDistanceFieldTrace.h>

#include <Core/Math/MathUtility.h>
#include <Shared/DistanceFieldSceneLayout.h>

#include "DistanceFieldRayInterval.h"

namespace rocks::render {

namespace {

// 셰이더(DistanceField/DistanceFieldObjectTrace.rsh)와 같은 값이다.
constexpr uint32 MeshFieldTraceSteps = 64;
constexpr double MeshFieldTraceMinStep = 1.0 / (16.0 * 64.0);
constexpr double MeshFieldTraceMipStepBack = 6.0;
constexpr double MeshFieldTraceFinerMipBand = 0.25;

Vec3d MeshFieldColumn(Span<const shader::ShaderFloat4> objectRow, uint32 row) noexcept {
    const shader::ShaderFloat4& column = objectRow[DistanceFieldObjectWorldToVolume + row];
    return Vec3d(column.x, column.y, column.z);
}

} // namespace

DistanceFieldObjectHit TraceDistanceFieldObject(Span<const shader::ShaderFloat4> objectRow,
                                                Span<const MeshDistanceFieldMipBytes> mips,
                                                uint32 residentMips, const Vec3d& start,
                                                const Vec3d& direction,
                                                double maxDistance) noexcept {
    DistanceFieldObjectHit hit;
    hit.distance = maxDistance;
    const uint32 count = static_cast<uint32>(mips.Size());
    const uint32 resident = math::Min(residentMips, count);
    if (resident == 0) {
        return hit;
    }

    const Vec3d volumeStart = DistanceFieldVolumePosition(objectRow, start);
    const Vec3d volumeRay(Dot(MeshFieldColumn(objectRow, 0), direction),
                          Dot(MeshFieldColumn(objectRow, 1), direction),
                          Dot(MeshFieldColumn(objectRow, 2), direction));
    const double volumePerWorld = volumeRay.Length();
    const Vec3d volumeDirection = volumeRay * (1.0 / volumePerWorld);
    const shader::ShaderFloat4& extent = objectRow[DistanceFieldObjectVolumeExtent];
    const detail::DistanceFieldRayInterval interval = detail::DistanceFieldBoxInterval(
        volumeStart, volumeDirection, Vec3d(extent.x, extent.y, extent.z),
        maxDistance * volumePerWorld);
    if (!(interval.enter < interval.leave)) {
        return hit;
    }

    const double expand = math::Abs(static_cast<double>(extent.w));
    double time = interval.enter;
    uint32 mipIndex = 0;
    bool left = false;
    while (hit.steps < MeshFieldTraceSteps && !hit.found && !left) {
        const MeshDistanceFieldMipBytes& mip = mips[count - 1 - mipIndex];
        const double width = mip.mip.maxDistance;
        double surface = SampleMeshDistanceField(mip, volumeStart + volumeDirection * time);
        const double expanded =
            expand * math::Clamp(time / math::Max(2.0 * expand, 1.0e-12), 0.0, 1.0);
        const double magnitude = math::Abs(surface);
        uint32 nextMip = mipIndex;
        if (magnitude >= width && mipIndex > 0) {
            nextMip = mipIndex - 1;
        } else if (magnitude < MeshFieldTraceFinerMipBand * width && mipIndex + 1 < resident) {
            surface -= MeshFieldTraceMipStepBack * expand;
            nextMip = mipIndex + 1;
        } else if (surface < expanded && mipIndex + 1 == resident) {
            hit.found = true;
            time = math::Clamp(time + surface - expanded, interval.enter, interval.leave);
        }

        if (!hit.found) {
            time += math::Max(surface, MeshFieldTraceMinStep);
            left = time > interval.leave + expanded;
            mipIndex = nextMip;
        }

        ++hit.steps;
    }

    // 걸음을 다 쓰면 그 자리를 맞은 것으로 본다.
    hit.found = hit.found || !left;
    if (hit.found) {
        hit.distance = math::Min(time / volumePerWorld, maxDistance);
    }

    return hit;
}

Vec3d DistanceFieldObjectHitNormal(Span<const shader::ShaderFloat4> objectRow,
                                   Span<const MeshDistanceFieldMipBytes> mips, uint32 residentMips,
                                   const Vec3d& position) noexcept {
    const Vec3d up(0.0, 0.0, 1.0);
    const uint32 count = static_cast<uint32>(mips.Size());
    if (count == 0) {
        return up;
    }

    const shader::ShaderFloat4& extent = objectRow[DistanceFieldObjectVolumeExtent];
    const Vec3d volume = DistanceFieldVolumePosition(objectRow, position);
    const Vec3d clamped(math::Clamp(volume.x, -static_cast<double>(extent.x), double{extent.x}),
                        math::Clamp(volume.y, -static_cast<double>(extent.y), double{extent.y}),
                        math::Clamp(volume.z, -static_cast<double>(extent.z), double{extent.z}));
    const uint32 resident = math::Clamp(residentMips, 1u, count);
    const Vec3d gradient = MeshDistanceFieldGradient(mips[count - resident], clamped);
    // 기울기는 역전치로 옮긴다.
    const Vec3d normal = MeshFieldColumn(objectRow, 0) * gradient.x +
                         MeshFieldColumn(objectRow, 1) * gradient.y +
                         MeshFieldColumn(objectRow, 2) * gradient.z;
    const double length = normal.Length();
    return length > 0.0 ? normal * (1.0 / length) : up;
}

} // namespace rocks::render
