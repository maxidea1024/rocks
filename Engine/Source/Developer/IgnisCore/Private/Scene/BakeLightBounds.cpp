#include "BakeLightBounds.h"

#include <Core/Math/MathUtility.h>
#include <DeterministicMath/DeterministicMath.h>

namespace rocks::ignis {

namespace BakeLightBounds_cpp {

constexpr double HalfTurnDegrees = 180.0;

double SquareOf(double value) noexcept {
    return value * value;
}

double CosineOf(const BakeLight& light) noexcept {
    return deterministic::CosPi(static_cast<double>(light.outerConeAngle) / HalfTurnDegrees);
}

double SineOf(const BakeLight& light) noexcept {
    return deterministic::SinPi(static_cast<double>(light.outerConeAngle) / HalfTurnDegrees);
}

// 원뿔의 경계 구다(UE Sphere.h FMath::ComputeBoundingSphereForCone).
BakeSphere ConeSphereOf(const BakeLight& light, const Vec3d& position) noexcept {
    constexpr double CosineOfEighthTurn = 0.70710678118;
    const Vec3d direction(light.direction);
    const double length = light.attenuationRadius;
    const double cosine = CosineOf(light);
    if (cosine < CosineOfEighthTurn) {
        return BakeSphere{position + direction * (length * cosine), length * SineOf(light)};
    }

    const double radius = length / (2.0 * cosine);
    return BakeSphere{position + direction * radius, radius};
}

// 원뿔과 구의 검사다(UE SpotLightComponent.cpp AffectsBounds). 원뿔을 구 반지름만큼 뒤로 민 원뿔에
// 구의 중심이 들어야 하고, 꼭짓점 뒤쪽이면 꼭짓점이 구 안에 있어야 한다.
bool DoesConeReach(const BakeLight& light, const Vec3d& position,
                   const BakeSphere& sphere) noexcept {
    const Vec3d direction(light.direction);
    const double cosine = CosineOf(light);
    const double sine = SineOf(light);
    const Vec3d fromApex = sphere.center - position;
    const Vec3d fromShifted = fromApex + direction * (sphere.radius / sine);
    const double along = Dot(direction, fromShifted);
    if (!(along > 0.0 && SquareOf(along) >= Dot(fromShifted, fromShifted) * SquareOf(cosine))) {
        return false;
    }

    const double behind = -Dot(direction, fromApex);
    const double distanceSquared = Dot(fromApex, fromApex);
    if (behind > 0.0 && SquareOf(behind) >= distanceSquared * SquareOf(sine)) {
        return distanceSquared <= SquareOf(sphere.radius);
    }

    return true;
}

double Clamp(double value, double low, double high) noexcept {
    return math::Min(math::Max(value, low), high);
}

// 상자의 꼭짓점 가운데 rect 광원 앞쪽에 놓인 것이 있는지다.
bool HasCornerInFront(const BakeLight& light, const BakeBox& box) noexcept {
    for (uint32 corner = 0; corner < BakeBox::CornerCount; ++corner) {
        if (Dot(box.CornerAt(corner) - Vec3d(light.position), Vec3d(light.direction)) >= 0.0) {
            return true;
        }
    }

    return false;
}

// position에 놓은 light의 경계 구다.
BakeSphere SphereAt(const BakeLight& light, const Vec3d& position) noexcept {
    return light.type == BakeLightType::Spot
               ? ConeSphereOf(light, position)
               : BakeSphere{position, static_cast<double>(light.attenuationRadius)};
}

// position에 놓은 light가 sphere에 닿는지다. slack(cm)만큼 떨어진 것까지 닿은 것이다.
bool DoesReachSphere(const BakeLight& light, const Vec3d& position, const BakeSphere& sphere,
                     double slack) noexcept {
    const Vec3d offset = sphere.center - position;
    if (Dot(offset, offset) >
        SquareOf(static_cast<double>(light.attenuationRadius) + sphere.radius + slack)) {
        return false;
    }

    return light.type != BakeLightType::Spot ||
           DoesConeReach(light, position, BakeSphere{sphere.center, sphere.radius + slack});
}

} // namespace BakeLightBounds_cpp

BakeSphere BakeLightSphere(const BakeLight& light) noexcept {
    return BakeLightBounds_cpp::SphereAt(light, Vec3d(light.position));
}

bool DoBakeLightsReachEachOther(const BakeLight& left, const BakeLight& right) noexcept {
    using namespace BakeLightBounds_cpp;
    if (left.type == BakeLightType::Directional || right.type == BakeLightType::Directional) {
        return true;
    }

    // 막 닿은 두 구의 답이 원점에 따라 남은 반올림으로 갈리지 않게 한다(cm).
    constexpr double TouchSlack = 1.0e-4;
    const Vec3d offset = (Vec3d(right.position) - Vec3d(left.position)) +
                         (Vec3d(right.positionRemainder) - Vec3d(left.positionRemainder));
    // 먼 쌍은 원뿔의 구를 구하지 않고 거른다. 구의 어느 점도 원뿔의 꼭짓점에서 길이의 √2배보다 멀지
    // 않으므로 아래 판정과 답이 같다.
    constexpr double FarthestInConeSphere = 1.4143;
    const double farthest = static_cast<double>(left.attenuationRadius) +
                            static_cast<double>(right.attenuationRadius) * FarthestInConeSphere +
                            TouchSlack;
    if (Dot(offset, offset) > SquareOf(farthest)) {
        return false;
    }

    const Vec3d origin;
    return DoesReachSphere(left, origin, SphereAt(right, offset), TouchSlack) &&
           DoesReachSphere(right, offset, SphereAt(left, origin), TouchSlack);
}

bool DoesBakeLightReachBox(const BakeLight& light, const BakeBox& box) noexcept {
    using namespace BakeLightBounds_cpp;
    if (light.type == BakeLightType::Directional) {
        return true;
    }

    if (box.isEmpty) {
        return false;
    }

    const Vec3d position(light.position);
    const Vec3d nearest(Clamp(position.x, box.low.x, box.high.x),
                        Clamp(position.y, box.low.y, box.high.y),
                        Clamp(position.z, box.low.z, box.high.z));
    const Vec3d offset = nearest - position;
    if (Dot(offset, offset) > SquareOf(light.attenuationRadius)) {
        return false;
    }

    if (light.type == BakeLightType::Rect) {
        return HasCornerInFront(light, box);
    }

    const Vec3d half = (box.high - box.low) * 0.5;
    const BakeSphere around{box.low + half, half.Length()};
    return light.type != BakeLightType::Spot || DoesConeReach(light, position, around);
}

} // namespace rocks::ignis
