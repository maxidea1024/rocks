#include <FoliageTools/Placement/FoliageBrushSampling.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/VectorUtility.h>

namespace rocks {

namespace {

// 가장자리에서 선분이 사라지지 않게 하는 값이다(UE와 같다).
constexpr double FoliageSmallestDepthSquared = 0.001;

} // namespace

FoliageTraceSegment RandomSegmentInBrush(const Vec3d& center, const Vec3d& normal, double radius,
                                         RandomStream& random) noexcept {
    // 넓이가 반지름의 제곱에 비례하므로 제곱을 고르게 뽑는다.
    const double distanceSquared = static_cast<double>(random.NextFloat01());
    const double angle = static_cast<double>(random.NextFloat01()) * math::TwoPi<double>;
    const double distance = math::Sqrt(distanceSquared);
    Vec3d axis1;
    Vec3d axis2;
    math::FindBestAxisVectors(normal, axis1, axis2);
    const Vec3d point =
        axis1 * (distance * math::Cos(angle)) + axis2 * (distance * math::Sin(angle));
    const Vec3d depth =
        normal * math::Sqrt(math::Max(1.0 - distanceSquared, FoliageSmallestDepthSquared));
    return FoliageTraceSegment{center + (point + depth) * radius,
                               center + (point - depth) * radius};
}

} // namespace rocks
