#include "PolyteVoxelSurroundings.h"

#include <Core/Math/MathUtility.h>

namespace rocks::polyte_build {

namespace {

namespace polyte_voxel_surroundings {

// 놓은 상자는 float이므로 그 반올림보다 넉넉히 넓혀 모은다.
constexpr double Padding = 1.0e-6;

Vec3d Padded(const Vec3d& center, const Vec3d& half) noexcept {
    const Vec3d extent = center.GetAbs() + half;
    return half + extent * Padding;
}

// 선분이 상자에 들어가는 자리까지 가리지 않고, 지날 수 없는 것만 거른다. inverse는 방향의 역수다.
bool MayCross(const Vec3d& low, const Vec3d& high, const Vec3d& origin, const Vec3d& inverse,
              double limit) noexcept {
    const double x0 = (low.x - origin.x) * inverse.x;
    const double x1 = (high.x - origin.x) * inverse.x;
    const double y0 = (low.y - origin.y) * inverse.y;
    const double y1 = (high.y - origin.y) * inverse.y;
    const double z0 = (low.z - origin.z) * inverse.z;
    const double z1 = (high.z - origin.z) * inverse.z;
    const double enter =
        math::Max(math::Max(math::Min(x0, x1), math::Min(y0, y1)), math::Min(z0, z1));
    const double leave =
        math::Min(math::Min(math::Max(x0, x1), math::Max(y0, y1)), math::Max(z0, z1));
    return enter <= leave && leave >= 0.0 && enter <= limit;
}

// 축에 나란한 광선의 역수를 아주 큰 값으로 둔다. 상자를 넓혀 두었으므로 면에 붙은 광선도 안쪽이다.
double Inverse(double value) noexcept {
    constexpr double Smallest = 1.0e-200;
    return math::Abs(value) > Smallest ? 1.0 / value : 1.0 / Smallest;
}

} // namespace polyte_voxel_surroundings

} // namespace

VoxelSurroundings::VoxelSurroundings(const VoxelSource& source, const Vec3d& center,
                                     double half) noexcept
    : source_(source) {
    using namespace polyte_voxel_surroundings;
    const Vec3d reach = Padded(center, Vec3d(half, half, half));
    if (!Add(0, center, reach)) {
        return;
    }

    source_.tree_.ForEachIn(center - reach, center + reach, [&](uint32 number) noexcept {
        const Placement& placement = source_.attachments_[number].placement;
        return Add(number + 1, placement.InversePoint(center),
                   Padded(placement.InversePoint(center), placement.InverseHalf(reach)));
    });
}

bool VoxelSurroundings::Add(uint32 placed, const Vec3d& center, const Vec3d& half) noexcept {
    using namespace polyte_voxel_surroundings;
    const uint32 found = source_.SurfaceOf(placed).Tree().CollectLeaves(
        center - half, center + half,
        Span<TriangleBvh::Leaf>(leaves_ + count_, MaxLeaves - count_));
    const uint32 first = count_;
    count_ += found;
    if (count_ > MaxLeaves) {
        return false;
    }

    for (uint32 index = first; index < count_; ++index) {
        const TriangleBvh::Leaf& leaf = leaves_[index];
        Vec3 low = leaf.min;
        Vec3 high = leaf.max;
        if (placed != 0) {
            source_.attachments_[placed - 1].placement.Box(leaf.min, leaf.max, low, high);
        }

        const Vec3d middle = (Vec3d(low) + Vec3d(high)) * 0.5;
        const Vec3d size = Padded(middle, (Vec3d(high) - Vec3d(low)) * 0.5);
        boxes_[index] = Near{middle - size, middle + size};
        placed_[index] = placed;
    }

    return true;
}

VoxelSourceHit VoxelSurroundings::Trace(const Vec3d& origin,
                                        const Vec3d& direction) const noexcept {
    using namespace polyte_voxel_surroundings;
    if (count_ > MaxLeaves) {
        return source_.Trace(origin, direction);
    }

    VoxelSourceHit best;
    const Vec3d inverse(Inverse(direction.x), Inverse(direction.y), Inverse(direction.z));
    uint32 index = 0;
    while (index < count_) {
        const uint32 placed = placed_[index];
        const double limit = best.found ? best.distance * (1.0 + Padding) : 1.0;
        const VoxelSource::Placed* attachment = nullptr;
        Vec3d from = origin;
        Vec3d along = direction;
        bool moved = placed == 0;
        TriangleBvhHit hit;
        hit.distance = 1.0;
        for (; index < count_ && placed_[index] == placed; ++index) {
            if (!MayCross(boxes_[index].low, boxes_[index].high, origin, inverse, limit)) {
                continue;
            }

            if (!moved) {
                attachment = &source_.attachments_[placed - 1];
                from = attachment->placement.InversePoint(origin);
                along = attachment->placement.InverseDirection(direction);
                moved = true;
            }

            source_.SurfaceOf(placed).Tree().HitLeaf(leaves_[index], from, along, hit);
        }

        const bool closer = hit.triangle != TriangleBvhNoTriangle &&
                            (!best.found || hit.distance < best.distance ||
                             (hit.distance == best.distance && placed < best.placed));
        if (closer &&
            (attachment == nullptr || BoxTree::Crosses(attachment->box, origin, direction,
                                                       best.found ? best.distance : 1.0))) {
            best = VoxelSourceHit{true, hit.distance, hit.triangle, placed};
        }
    }

    return best;
}

} // namespace rocks::polyte_build
