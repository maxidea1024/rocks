#include "ChainCurveFit.h"

#include <Base/Types.h>
#include <Core/Assert.h>
#include <Core/Math/MathUtility.h>
#include <IkRig/IkMath.h>

namespace rocks::retarget_detail {

namespace {

// 이보다 짧은 뼈와 조각은 방향이 없다(cm).
constexpr double MinimumSegment = 1.0e-4;

// 꺾은선 위의 한 점과, 그 점이 있는 조각이다.
struct CurvePoint {
    Vec3d position;
    usize segment = 0;
};

// start에서 direction(단위)으로 가는 반직선에서, center로부터 distance만큼 떨어진 먼 쪽의 점이다.
// 닿지 않으면 center에서 가장 가까운 점이다.
Vec3d ReachAlong(const Vec3d& start, const Vec3d& direction, const Vec3d& center,
                 double distance) noexcept {
    const Vec3d foot = start + direction * Dot(center - start, direction);
    const double across = DistanceSquared(foot, center);
    return foot + direction * math::Sqrt(math::Max(distance * distance - across, 0.0));
}

// 길이가 있는 마지막 조각의 방향이다. 없으면 0 벡터다.
Vec3d LastDirection(Span<const Vec3d> line) noexcept {
    for (usize point = line.Size(); point-- > 1;) {
        const Vec3d direction = ik_math::SafeNormal(line[point] - line[point - 1]);
        if (direction != Vec3d::Zero()) {
            return direction;
        }
    }

    return Vec3d::Zero();
}

// from에서 앞으로 가며 center에서 distance만큼 떨어진 첫 점을 찾는다. 선이 모자라면 끝을
// lastDirection으로 늘인다.
CurvePoint FindOnLine(Span<const Vec3d> line, const CurvePoint& from, const Vec3d& center,
                      double distance, const Vec3d& lastDirection) noexcept {
    Vec3d start = from.position;
    for (usize segment = from.segment; segment + 1 < line.Size(); ++segment) {
        const Vec3d end = line[segment + 1];
        const Vec3d direction = ik_math::SafeNormal(end - start);
        if (direction != Vec3d::Zero() && Distance(end, center) >= distance) {
            return {ReachAlong(start, direction, center, distance), segment};
        }

        start = end;
    }

    return {ReachAlong(start, lastDirection, center, distance), line.Size() - 1};
}

} // namespace

void FitChainToLine(Span<const Vec3d> line, Span<Transform3d> bones) noexcept {
    ROCKS_ASSERT(line.Size() >= 2 && !bones.IsEmpty());
    const Vec3d lastDirection = LastDirection(line);
    if (lastDirection == Vec3d::Zero()) {
        return;
    }

    CurvePoint at{line[0], 0};
    for (usize link = 0; link + 1 < bones.Size(); ++link) {
        const Vec3d start = bones[link].translation;
        const Vec3d end = bones[link + 1].translation;
        const double length = Distance(start, end);
        if (length < MinimumSegment) {
            continue;
        }

        at = FindOnLine(line, at, start, length, lastDirection);
        const Quatd swing = ik_math::RotationBetween(end - start, at.position - start);
        bones[link].rotation = swing * bones[link].rotation;
        // 뒤의 본들은 자리만 따라간다. 회전을 지켜 비틀림이 남는다.
        const Vec3d moved = start + swing.RotateVector(end - start) - end;
        for (Transform3d& after : bones.Mid(link + 1)) {
            after.translation += moved;
        }
    }
}

} // namespace rocks::retarget_detail
