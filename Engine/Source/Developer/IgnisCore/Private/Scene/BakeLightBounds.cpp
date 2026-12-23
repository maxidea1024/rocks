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
BakeSphere ConeSphereOf(const BakeLight& light) noexcept {
    constexpr double CosineOfEighthTurn = 0.70710678118;
    const Vec3d position(light.position);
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
bool DoesConeReach(const BakeLight& light, const BakeSphere& sphere) noexcept {
    const Vec3d position(light.position);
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

} // namespace BakeLightBounds_cpp

BakeSphere BakeLightSphere(const BakeLight& light) noexcept {
    return light.type == BakeLightType::Spot
               ? BakeLightBounds_cpp::ConeSphereOf(light)
               : BakeSphere{Vec3d(light.position), static_cast<double>(light.attenuationRadius)};
}

bool DoesBakeLightReachSphere(const BakeLight& light, const BakeSphere& sphere) noexcept {
    using namespace BakeLightBounds_cpp;
    if (light.type == BakeLightType::Directional) {
        return true;
    }

    const Vec3d offset = sphere.center - Vec3d(light.position);
    if (Dot(offset, offset) > SquareOf(light.attenuationRadius + sphere.radius)) {
        return false;
    }

    return light.type != BakeLightType::Spot || DoesConeReach(light, sphere);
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
    return light.type != BakeLightType::Spot || DoesConeReach(light, around);
}

} // namespace rocks::ignis
