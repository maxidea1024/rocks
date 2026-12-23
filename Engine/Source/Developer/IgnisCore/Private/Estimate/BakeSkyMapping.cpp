#include <IgnisCore/Estimate/BakeSkyMapping.h>

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>
#include <IgnisCore/Estimate/BakeSampling.h>

namespace rocks::ignis {

namespace BakeSkyMapping_cpp {

double WithSign(double magnitude, double sign) noexcept {
    return sign < 0.0 ? -magnitude : magnitude;
}

} // namespace BakeSkyMapping_cpp

Vec3d BakeSkyDirection(const Vec2d& uv) noexcept {
    using namespace BakeSkyMapping_cpp;
    const double x = 2.0 * uv.x - 1.0;
    const double y = 2.0 * uv.y - 1.0;
    const double signedDistance = 1.0 - (math::Abs(x) + math::Abs(y));
    const double radius = 1.0 - math::Abs(signedDistance);
    // 사분원 안 각도 / π다. 가운데 점에서는 각도에 뜻이 없다.
    const double turn = radius > 0.0 ? 0.25 * ((math::Abs(y) - math::Abs(x)) / radius + 1.0) : 0.0;
    const double ring = radius * math::Sqrt(math::Max(2.0 - radius * radius, 0.0));
    const double first = WithSign(ring * math::Abs(deterministic::CosPi(turn)), x);
    const double second = WithSign(ring * math::Abs(deterministic::SinPi(turn)), y);
    const double axis = WithSign(1.0 - radius * radius, signedDistance);
    return Vec3d(axis, first, second);
}

Vec2d BakeSkyUv(const Vec3d& direction) noexcept {
    using namespace BakeSkyMapping_cpp;
    const double first = math::Abs(direction.y);
    const double second = math::Abs(direction.z);
    const double radius = math::Sqrt(math::Max(1.0 - math::Abs(direction.x), 0.0));
    const double phase =
        first == 0.0 && second == 0.0 ? 0.0 : deterministic::Atan2(second, first) * (2.0 / BakePi);
    double x = radius - phase * radius;
    double y = phase * radius;
    if (direction.x < 0.0) {
        const double swapped = 1.0 - y;
        y = 1.0 - x;
        x = swapped;
    }

    return Vec2d(WithSign(x, direction.y) * 0.5 + 0.5, WithSign(y, direction.z) * 0.5 + 0.5);
}

} // namespace rocks::ignis
