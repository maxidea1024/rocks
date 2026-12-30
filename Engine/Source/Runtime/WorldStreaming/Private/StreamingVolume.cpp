#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <World/Streaming/StreamingSourceShape.h>
#include <WorldStreaming/StreamingVolume.h>

namespace rocks {

namespace {

constexpr double FullAngle = 360.0;
constexpr double HalfAngle = 180.0;

// yaw만 남긴 회전이다.
Quatd YawOnly(const Quatd& rotation) noexcept {
    auto angles = Rotator<double>::TryFromQuaternion(rotation);
    return Rotator<double>(0.0, angles ? angles.Value().yaw : 0.0, 0.0).ToQuaternion();
}

double RadiusOf(const StreamingSourceShape& shape, int32 loadingRange) noexcept {
    return shape.useGridLoadingRange
               ? static_cast<double>(loadingRange) * static_cast<double>(shape.loadingRangeScale)
               : static_cast<double>(shape.radius);
}

// 중심에서 모서리로 가는 단위 방향의, 축 기준 sin과 cos이다(XY 평면).
struct CornerAngle {
    double sine = 0.0;
    double cosine = 0.0;
};

CornerAngle AngleOf(const StreamingVolume& volume, double x, double y) noexcept {
    const double dx = x - volume.center.x;
    const double dy = y - volume.center.y;
    const double lengthSquared = dx * dx + dy * dy;
    if (lengthSquared <= 0.0) {
        return {};
    }

    const double scale = math::InvSqrt(lengthSquared);
    return {(volume.axis.x * dy - volume.axis.y * dx) * scale,
            (volume.axis.x * dx + volume.axis.y * dy) * scale};
}

// 네 모서리가 모두 부채꼴 밖 한쪽에 있을 때만 거짓이다(UE FSphericalSector::IntersectsBox —
// WorldPartitionStreamingSource.cpp:226).
bool IntersectsSector(const StreamingVolume& volume, const Box<double>& bounds) noexcept {
    const CornerAngle corners[] = {
        AngleOf(volume, bounds.min.x, bounds.min.y), AngleOf(volume, bounds.max.x, bounds.min.y),
        AngleOf(volume, bounds.max.x, bounds.max.y), AngleOf(volume, bounds.min.x, bounds.max.y)};
    if (volume.angle <= HalfAngle) {
        const double limit = math::Sin(math::DegreesToRadians(volume.angle * 0.5));
        bool left = true;
        bool right = true;
        bool behind = true;
        for (const CornerAngle& corner : corners) {
            left = left && corner.sine < -limit;
            right = right && corner.sine > limit;
            behind = behind && corner.cosine < 0.0;
        }

        return !left && !right && !behind;
    }

    // 뒤쪽에 남은 빈 부채꼴 안에 통째로 들면 만나지 않는다.
    const double limit = math::Sin(math::DegreesToRadians((FullAngle - volume.angle) * 0.5));
    for (const CornerAngle& corner : corners) {
        if (corner.cosine >= 0.0 || math::Abs(corner.sine) >= limit) {
            return true;
        }
    }

    return false;
}

} // namespace

bool SelectsStreamingGrid(const StreamingSource& source, Name gridName) noexcept {
    const bool include = source.targetBehavior == StreamingSourceTargetBehavior::Include;
    if (include && source.targetGrids.IsEmpty()) {
        return true;
    }

    for (const Name& name : source.targetGrids) {
        if (name == gridName) {
            return include;
        }
    }

    return !include;
}

uint32 StreamingVolumeCount(const StreamingSource& source) noexcept {
    return source.shapes.IsEmpty() ? 1 : static_cast<uint32>(source.shapes.Size());
}

Optional<StreamingVolume> MakeStreamingVolume(const StreamingSource& source,
                                              const StreamingGrid& grid, uint32 index) noexcept {
    // 모양이 없으면 기본 모양(격자 로드 범위 구)이다.
    return MakeStreamingVolume(
        source.location, source.rotation, grid.is2D || source.force2D,
        source.shapes.IsEmpty() ? StreamingSourceShape() : source.shapes[index], grid.loadingRange);
}

Optional<StreamingVolume> MakeStreamingVolume(const Vec3d& location, const Quatd& sourceRotation,
                                              bool ignoresHeight, const StreamingSourceShape& shape,
                                              int32 loadingRange) noexcept {
    StreamingVolume volume;
    volume.ignoresHeight = ignoresHeight;
    volume.radius = RadiusOf(shape, loadingRange);
    volume.angle =
        shape.isSector ? math::Min(static_cast<double>(shape.sectorAngle), FullAngle) : FullAngle;
    if (!math::IsFinite(volume.radius) || volume.radius <= 0.0 || !math::IsFinite(volume.angle) ||
        volume.angle <= 0.0 || !shape.location.IsFinite() || !shape.rotation.IsFinite()) {
        return {};
    }

    const Quatd rotation = volume.ignoresHeight ? YawOnly(sourceRotation) : sourceRotation;
    const Rotator<double> turn =
        volume.ignoresHeight ? Rotator<double>(0.0, shape.rotation.yaw, 0.0) : shape.rotation;
    const Vec3d offset =
        volume.ignoresHeight ? Vec3d(shape.location.x, shape.location.y, 0.0) : shape.location;
    volume.center = location + rotation.RotateVector(offset);
    volume.axis = rotation.RotateVector(turn.Vector());
    return volume;
}

bool IntersectsStreamingVolume(const StreamingVolume& volume, const Box<double>& bounds) noexcept {
    const double x = math::Clamp(volume.center.x, bounds.min.x, bounds.max.x) - volume.center.x;
    const double y = math::Clamp(volume.center.y, bounds.min.y, bounds.max.y) - volume.center.y;
    const double z =
        volume.ignoresHeight
            ? 0.0
            : math::Clamp(volume.center.z, bounds.min.z, bounds.max.z) - volume.center.z;
    if (x * x + y * y + z * z > volume.radius * volume.radius) {
        return false;
    }

    return volume.angle >= FullAngle || IntersectsSector(volume, bounds);
}

} // namespace rocks
