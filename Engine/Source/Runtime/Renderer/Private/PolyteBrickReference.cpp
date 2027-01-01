#include "PolyteBrickReference.h"

#include <Platform/PlatformMath.h>

namespace rocks::render::polyte_reference {

namespace {

using platform::PlatformMath;

// 직교 투영에서 자르지 않는 view의 가까운 쪽 끝이다.
constexpr double NoNearPlane = -1.0e30;
// 광선 위의 자리가 float에서 달라질 수 있는 폭(voxel)과 깊이의 상대 오차다.
constexpr double VoxelTolerance = 0.05;
constexpr double DepthTolerance = 8.0e-6;

// 행렬의 이동을 뺀 clip 방향이다.
ClipPosition ClipDirection(const PolyteCullCamera& camera, const Vec3d& direction) noexcept {
    const ClipPosition end = ToClip(camera, direction);
    const ClipPosition start = ToClip(camera, Vec3d(0.0, 0.0, 0.0));
    return ClipPosition{end.x - start.x, end.y - start.y, end.z - start.z, end.w - start.w};
}

} // namespace

bool IsVoxelHit(IntVec2 pixel, uint32 frame, uint32 place, uint32 cell, uint32 coverage) noexcept {
    uint32 hash = static_cast<uint32>(pixel.x) | static_cast<uint32>(pixel.y) << 16;
    hash = (hash ^ place) * 0x9E3779B1u;
    hash ^= hash >> 15;
    hash = (hash ^ (cell | frame << 13)) * 0x85EBCA77u;
    hash ^= hash >> 13;
    hash *= 0xC2B2AE3Du;
    hash ^= hash >> 16;
    return hash % 255u < coverage;
}

Result<BrickReference> BrickReference::Open(const Placement& placement, const PolytePageView& page,
                                            const PolytePageCluster& cluster, uint32 index,
                                            uint32 place) noexcept {
    using Out = Result<BrickReference>;
    BrickReference result;
    result.brick_ = page.Brick(cluster, index);
    result.place_ = place;
    result.firstCell_ = index * CellCount;
    result.frame_ = placement.view.noiseFrame % PolyteNoiseFrames;
    uint32 voxel = result.brick_.firstVoxel;
    for (uint32 cell = 0; cell < CellCount; ++cell) {
        if ((result.brick_.mask >> cell & 1) != 0) {
            result.coverage_[cell] =
                cluster.voxelCoverage ? page.Attributes(cluster, voxel).voxelCoverage : uint8{255};
            ++voxel;
        }
    }

    SkinMatrix bone;
    const bool attached = placement.attachment != nullptr;
    const bool moves = attached || (placement.pose.Moves() && cluster.influences != 0);
    if (attached) {
        bone = *placement.attachment;
    } else if (moves) {
        const uint32 number = page.Influence(cluster, index, 0).bone;
        if (number >= placement.pose.BoneCount()) {
            return Out::Failure(ErrorCode::CorruptData);
        }

        bone = placement.pose.Bone(number);
    }

    const double size = cluster.voxelSize;
    const auto middle = [&result](uint32 axis) noexcept {
        return result.brick_.min[axis] + result.brick_.size[axis] * 0.5;
    };
    const Vec3d local = Vec3d(middle(0), middle(1), middle(2)) * size;
    const Vec3d halfSize =
        Vec3d(result.brick_.size[0], result.brick_.size[1], result.brick_.size[2]) * (size * 0.5);
    const auto posed = [&](const Vec3d& at) noexcept { return moves ? bone.Point(at) : at; };
    const Vec3d center = posed(local);
    const SplineMeshPlacement bent =
        placement.bend.PlaceAround(center, moves ? bone.Extent(halfSize) : halfSize);
    const auto placed = [&](const Vec3d& at) noexcept {
        return Translate(placement.transform, placement.view.current, bent.Point(posed(at)));
    };
    const Vec3d origin = placed(local);
    const Vec3d axes[3] = {placed(local + Vec3d(size, 0.0, 0.0)) - origin,
                           placed(local + Vec3d(0.0, size, 0.0)) - origin,
                           placed(local + Vec3d(0.0, 0.0, size)) - origin};
    result.Project(placement.view, origin, axes);
    return Out::Success(result);
}

void BrickReference::Project(const PolyteCullView& view, const Vec3d& center,
                             const Vec3d (&axes)[3]) noexcept {
    const PolyteCullCamera& camera = view.current;
    viewSize_ = camera.viewSize;
    orthographic_ = camera.viewToClip[3][3] >= 1.0f;
    depthScale_ = camera.viewToClip[2][2];
    depthOffset_ = camera.viewToClip[3][2];
    if (orthographic_ && depthScale_ == 0.0) {
        return;
    }

    const auto projected = [&](const ClipPosition& clip, double offset) noexcept {
        return Vec3d(clip.x, clip.y, orthographic_ ? (clip.z - offset) / depthScale_ : clip.w);
    };
    center_ = projected(ToClip(camera, center), depthOffset_);
    for (uint32 axis = 0; axis < 3; ++axis) {
        axes_[axis] = projected(ClipDirection(camera, axes[axis]), 0.0);
    }

    const double determinant = Dot(axes_[0], Cross(axes_[1], axes_[2]));
    if (determinant == 0.0) {
        // 납작하게 눌린 brick은 부피가 없다.
        return;
    }

    for (uint32 axis = 0; axis < 3; ++axis) {
        inverse_[axis] = Cross(axes_[(axis + 1) % 3], axes_[(axis + 2) % 3]) / determinant;
    }

    const bool clipped = !orthographic_ || view.nearClip;
    nearest_ = clipped ? static_cast<double>(view.nearPlane) - center_.z : NoNearPlane;
    MeasureRect(camera.viewSize);
}

void BrickReference::MeasureRect(IntVec2 size) noexcept {
    double low[2] = {1.0e30, 1.0e30};
    double high[2] = {-1.0e30, -1.0e30};
    double closest = 1.0e30;
    for (uint32 corner = 0; corner < 8; ++corner) {
        Vec3d at = center_;
        for (uint32 axis = 0; axis < 3; ++axis) {
            const double side = (corner >> axis & 1) != 0 ? 0.5 : -0.5;
            at = at + axes_[axis] * (side * brick_.size[axis]);
        }

        const double w = orthographic_ ? 1.0 : at.z;
        closest = math::Min(closest, w);
        const double point[2] = {(at.x / w * 0.5 + 0.5) * size.x, (0.5 - at.y / w * 0.5) * size.y};
        for (uint32 axis = 0; axis < 2; ++axis) {
            low[axis] = math::Min(low[axis], point[axis]);
            high[axis] = math::Max(high[axis], point[axis]);
        }
    }

    end_ = size;
    if (closest > 0.0) {
        const auto clamped = [](double value, int32 most) noexcept {
            return static_cast<int32>(math::Clamp(value, 0.0, static_cast<double>(most)));
        };
        first_ = IntVec2(clamped(low[0] - 1.0, size.x), clamped(low[1] - 1.0, size.y));
        end_ = IntVec2(clamped(high[0] + 2.0, size.x), clamped(high[1] + 2.0, size.y));
    }
}

Vec3d BrickReference::ToVoxels(const Vec3d& projected) const noexcept {
    return Vec3d(Dot(projected, inverse_[0]), Dot(projected, inverse_[1]),
                 Dot(projected, inverse_[2]));
}

BrickReference::Ray BrickReference::MakeRay(IntVec2 pixel) const noexcept {
    const double x = (pixel.x + 0.5) / viewSize_.x * 2.0 - 1.0;
    const double y = 1.0 - (pixel.y + 0.5) / viewSize_.y * 2.0;
    const double w = orthographic_ ? 1.0 : center_.z;
    Ray ray;
    ray.origin = ToVoxels(Vec3d(x * w - center_.x, y * w - center_.y, 0.0));
    ray.direction = ToVoxels(orthographic_ ? Vec3d(0.0, 0.0, 1.0) : Vec3d(x, y, 1.0));
    return ray;
}

bool BrickReference::IsFilled(IntVec2 pixel, uint32 cell) const noexcept {
    return (brick_.mask >> cell & 1) != 0 &&
           IsVoxelHit(pixel, frame_, place_, firstCell_ + cell, coverage_[cell]);
}

bool BrickReference::CrossCell(const Ray& ray, uint32 cell, double slack,
                               BrickCell& out) const noexcept {
    const uint32 places[3] = {cell & 3, cell >> 2 & 3, cell >> 4};
    double enter = nearest_;
    double leave = 1.0e30;
    for (uint32 axis = 0; axis < 3; ++axis) {
        const double low = places[axis] - brick_.size[axis] * 0.5 - slack;
        const double high = low + 1.0 + slack * 2.0;
        const double start = ray.origin[axis];
        const double step = ray.direction[axis];
        if (step == 0.0) {
            leave = start >= low && start <= high ? leave : NoNearPlane;
        } else {
            const double first = (low - start) / step;
            const double second = (high - start) / step;
            enter = math::Max(enter, math::Min(first, second));
            leave = math::Min(leave, math::Max(first, second));
        }
    }

    if (!(leave > enter)) {
        return false;
    }

    const double length = ray.direction.Length();
    const double depth = (enter + leave) * 0.5 + center_.z;
    const double device =
        orthographic_ ? depthScale_ * depth + depthOffset_ : depthScale_ + depthOffset_ / depth;
    const double slope =
        math::Abs(orthographic_ ? depthScale_ : depthOffset_ / (depth * depth)) / length;
    out.chord = (leave - enter) * length;
    // 가까운 평면으로 자르지 않는 view에서는 그 앞의 깊이를 평면에 누른다.
    out.depth = math::Min(device, 1.0);
    out.tolerance = slope * VoxelTolerance + DepthTolerance * math::Abs(device);
    return device >= 0.0;
}

} // namespace rocks::render::polyte_reference
