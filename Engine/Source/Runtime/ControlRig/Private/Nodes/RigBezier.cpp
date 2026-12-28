#include "RigBezier.h"

#include "RigNumbers.h"

#include <Base/InitializerList.h>
#include <Core/Assert.h>

namespace rocks::rig_nodes {

namespace {

// 곡선을 ratio에서 둘로 나누는 점들이다(드 카스텔조).
struct BezierSplit {
    BezierSplit(const Vec3d (&points)[4], double ratio) noexcept
        : left(Lerp(points[0], points[1], ratio)), right(Lerp(points[2], points[3], ratio)) {
        const Vec3d middle = Lerp(points[1], points[2], ratio);
        leftInner = Lerp(left, middle, ratio);
        rightInner = Lerp(middle, right, ratio);
        place = Lerp(leftInner, rightInner, ratio);
    }

    Vec3d left;
    Vec3d right;
    Vec3d leftInner;
    Vec3d rightInner;
    Vec3d place;
};

} // namespace

Vec3d RigBezier::At(double ratio) const noexcept {
    if (ratio <= 0.0) {
        return points[0];
    }

    return ratio >= 1.0 ? points[3] : BezierSplit(points, ratio).place;
}

Vec3d RigBezier::DirectionAt(double ratio) const noexcept {
    const BezierSplit split(points, ratio);
    // 접선, 지나온 쪽의 점들, 앞으로 갈 쪽의 점들이다.
    for (const Vec3d& way :
         {split.rightInner - split.leftInner, split.place - split.left, split.place - points[0],
          split.right - split.place, points[3] - split.place}) {
        const double length = way.Length();
        if (length > NearlyZeroLength) {
            return way / length;
        }
    }

    return Vec3d();
}

RigBezierPath::RigBezierPath(const RigBezier& curve, int32 samples) noexcept
    : curve_(curve), samples_(samples) {
    ROCKS_ASSERT(samples >= MinSamples && samples <= MaxSamples);
    Vec3d before = curve.points[0];
    for (int32 sample = 1; sample <= samples; ++sample) {
        const Vec3d place = curve.At(static_cast<double>(sample) / static_cast<double>(samples));
        distances_[sample] = distances_[sample - 1] + Distance(before, place);
        before = place;
    }
}

double RigBezierPath::RatioAt(double distance) const noexcept {
    if (distance <= 0.0) {
        return 0.0;
    }

    if (distance >= Length()) {
        return 1.0;
    }

    int32 sample = 1;
    while (distances_[sample] < distance) {
        ++sample;
    }

    // 앞의 거리는 distance보다 작으므로 둘의 차이는 0보다 크다.
    const double before = distances_[sample - 1];
    const double part = (distance - before) / (distances_[sample] - before);
    return (static_cast<double>(sample - 1) + part) / static_cast<double>(samples_);
}

} // namespace rocks::rig_nodes
