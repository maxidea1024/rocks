#include "BakeCapsuleLight.h"

#include "BakeSphericalRect.h"

#include <Core/Math/MathUtility.h>
#include <IgnisCore/Estimate/BakeSampling.h>

namespace rocks::ignis {

namespace BakeCapsuleLight_cpp {

// 넓이 0으로 나누지 않게 하는 가장 작은 반지름(cm)이다.
constexpr double MinimumRadius = 0.01;
// 보는 점이 캡슐 안에 들지 않게 반지름을 자르는 비(제곱)다.
constexpr double InsideClamp = 0.99;

double Clamp(double value, double low, double high) noexcept {
    return math::Min(math::Max(value, low), high);
}

// 보는 점에서 본 캡슐이다.
struct Capsule {
    Vec3d center;
    Vec3d axis;
    double length = 0.0;
    double radiusSquared = 0.0;
    double radiance = 0.0;
    // 경계다. usesCone이면 원뿔(축, 반각 sin², 입체각), 아니면 사각형이다.
    bool usesCone = false;
    Vec3d coneAxis;
    double coneSinSquared = 0.0;
    double coneSolidAngle = 0.0;
    BakeSphericalRect rect;
};

// 원뿔 하나로 감싼다.
void BoundByCone(Capsule& capsule, const Vec3d& axis, double sinSquared) noexcept {
    capsule.usesCone = true;
    capsule.coneAxis = axis.NormalizedOr(Vec3d::UnitZ());
    capsule.coneSinSquared = sinSquared;
    capsule.coneSolidAngle = BakeConeSolidAngle(sinSquared);
}

// 캡슐의 한쪽 끝(부호 side)에서 경계 사각형이 더 나가야 하는 길이다.
double ExtensionOf(const Capsule& capsule, double radius, double side) noexcept {
    const double offset = capsule.length * 0.5 * side;
    const Vec3d end = capsule.center + capsule.axis * offset;
    const double inverseDistance = 1.0 / end.Length();
    const double sphereSine = Clamp(radius * inverseDistance, 0.0, 1.0);
    const double sphereCosine = math::Sqrt(math::Max(1.0 - sphereSine * sphereSine, 0.0));
    const double axisCosine =
        Clamp(-Dot(capsule.axis, end) * inverseDistance, -1.0, 1.0) * (offset > 0.0 ? 1.0 : -1.0);
    const double axisSine = math::Sqrt(math::Max(1.0 - axisCosine * axisCosine, 0.0));
    return radius / (axisSine * sphereCosine + axisCosine * sphereSine);
}

void BoundCapsule(Capsule& capsule, double radius) noexcept {
    const double along = Dot(capsule.axis, capsule.center);
    const Vec3d toAxis = capsule.center - capsule.axis * along;
    const double axisDistanceSquared = toAxis.LengthSquared();
    if (axisDistanceSquared <= capsule.radiusSquared) {
        // 무한 원기둥 안이면 한쪽 끝의 구만 보인다.
        const Vec3d cap =
            capsule.center - capsule.axis * (capsule.length * 0.5 * (along < 0.0 ? -1.0 : 1.0));
        BoundByCone(capsule, cap, Clamp(capsule.radiusSquared / cap.LengthSquared(), 0.0, 1.0));
        return;
    }

    const double axisDistance = math::Sqrt(axisDistanceSquared);
    const Vec3d axisZ = -toAxis / axisDistance;
    const Vec3d axisX = Cross(capsule.axis, axisZ);
    const double cylinderSine = radius / axisDistance;
    const double width = radius / math::Sqrt(1.0 - cylinderSine * cylinderSine);
    const double before = ExtensionOf(capsule, radius, -1.0);
    const double after = ExtensionOf(capsule, radius, 1.0);
    const Vec3d center = capsule.center + capsule.axis * (0.5 * (after - before));
    const double extent = 0.5 * capsule.length + 0.5 * (before + after);
    capsule.rect = MakeBakeSphericalRect(center, axisX, capsule.axis, axisZ, width, extent);

    // 사각형의 두 끝을 잇는 호를 지름으로 하는 원뿔이다.
    const Vec3d first = center - capsule.axis * extent;
    const Vec3d last = center + capsule.axis * extent;
    const double firstLength = first.Length();
    const double lastLength = last.Length();
    const double cosine = Dot(first, last) / (firstLength * lastLength);
    const double sinSquared = Clamp(0.5 - 0.5 * cosine, 0.0, 1.0);
    if (BakeConeSolidAngle(sinSquared) < capsule.rect.solidAngle) {
        BoundByCone(capsule, first / firstLength + last / lastLength, sinSquared);
    }
}

Capsule MakeCapsule(const Vec3d& center, const Vec3d& axis, double radius, double length) noexcept {
    Capsule capsule;
    capsule.center = center;
    capsule.axis = axis;
    capsule.length = length;
    const double along = Clamp(Dot(axis, center), -0.5 * length, 0.5 * length);
    const double segmentDistanceSquared = (center - axis * along).LengthSquared();
    const double clamped = math::Max(
        math::Min(math::Sqrt(InsideClamp * segmentDistanceSquared), radius), MinimumRadius);
    capsule.radiusSquared = clamped * clamped;
    // 안쪽으로 들어가면 넓이도 줄지만 휘도가 끝없이 커지지 않게 한다. UE는 이 반지름이 표본과
    // 추적에서 다르다. 여기서는 표본 쪽 식을 둘 다에 쓴다(14.10.7절).
    const double lit = math::Max(clamped, 0.5 * math::Min(length, radius));
    capsule.radiance = 1.0 / (BakePi * lit * (lit + 0.5 * length));
    BoundCapsule(capsule, clamped);
    return capsule;
}

// 방향이 캡슐과 만나는지와 앞면까지의 거리다. 표본과 추적이 같은 판정을 써야 두 추정의 기댓값이
// 같다.
bool HitCapsule(const Capsule& capsule, const Vec3d& direction, double& distance) noexcept {
    const double along = Dot(direction, capsule.axis);
    const double across = 1.0 - along * along;
    const double half = 0.5 * capsule.length;
    // 광선이 축과 나란하면 가까운 쪽 끝이다.
    double offset = Dot(capsule.center, capsule.axis) > 0.0 ? -half : half;
    if (across > 0.0) {
        const Vec3d toward = direction * along - capsule.axis;
        offset = Clamp(Dot(capsule.center, toward) / across, -half, half);
    }

    const Vec3d sphere = capsule.center + capsule.axis * offset;
    const double forward = Dot(direction, sphere);
    const double missSquared = Cross(direction, sphere).LengthSquared();
    if (forward <= 0.0 || missSquared > capsule.radiusSquared) {
        return false;
    }

    distance = math::Max(forward - math::Sqrt(capsule.radiusSquared - missSquared), 0.0);
    return true;
}

double InversePdfOf(const Capsule& capsule, const Vec3d& direction) noexcept {
    if (capsule.usesCone) {
        return capsule.coneSolidAngle;
    }

    const double forward = Dot(direction, capsule.rect.axisZ);
    const double distance = capsule.rect.z0 / forward;
    return BakeSphericalRectInversePdf(capsule.rect, direction, distance * distance);
}

BakeLightShape ShapeOf(const Capsule& capsule, const Vec3d& direction) noexcept {
    BakeLightShape out;
    if (!HitCapsule(capsule, direction, out.distance)) {
        return out;
    }

    out.isHit = true;
    out.direction = direction;
    out.radiance = capsule.radiance;
    out.inversePdf = InversePdfOf(capsule, direction);
    out.radianceOverPdf = out.radiance * out.inversePdf;
    return out;
}

} // namespace BakeCapsuleLight_cpp

BakeLightShape SampleBakeCapsule(const Vec3d& center, const Vec3d& axis, double radius,
                                 double length, double u, double v) noexcept {
    using namespace BakeCapsuleLight_cpp;
    const Capsule capsule = MakeCapsule(center, axis, radius, length);
    const Vec3d direction =
        capsule.usesCone
            ? BakeTangentToWorld(SampleBakeCone(u, v, capsule.coneSinSquared), capsule.coneAxis)
            : SampleBakeSphericalRect(capsule.rect, u, v);
    return ShapeOf(capsule, direction.NormalizedOr(Vec3d::UnitZ()));
}

BakeLightShape EvaluateBakeCapsule(const Vec3d& center, const Vec3d& axis, double radius,
                                   double length, const Vec3d& direction) noexcept {
    using namespace BakeCapsuleLight_cpp;
    return ShapeOf(MakeCapsule(center, axis, radius, length), direction);
}

} // namespace rocks::ignis
