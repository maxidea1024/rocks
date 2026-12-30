#include <ControlRig/RigAngles.h>

#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

namespace rocks {

namespace {

// 가운데 축의 코사인이 이보다 작으면 짐벌이 잠긴 것으로 본다. 두 축을 나눌 정밀도가 없다.
constexpr double GimbalCosine = 1.0e-7;

struct RigAxisOrder {
    // 먼저 돌리는 축부터다.
    uint32 first;
    uint32 middle;
    uint32 last;
    // X → Y → Z로 도는 차례면 1, 거꾸로면 −1이다.
    double parity;
};

constexpr RigAxisOrder AxisOrderOf(RigRotationOrder order) noexcept {
    switch (order) {
    case RigRotationOrder::XYZ:
        return {0, 1, 2, 1.0};
    case RigRotationOrder::XZY:
        return {0, 2, 1, -1.0};
    case RigRotationOrder::YXZ:
        return {1, 0, 2, -1.0};
    case RigRotationOrder::YZX:
        return {1, 2, 0, 1.0};
    case RigRotationOrder::ZXY:
        return {2, 0, 1, 1.0};
    case RigRotationOrder::ZYX:
        return {2, 1, 0, -1.0};
    }

    return {0, 1, 2, 1.0};
}

// 축을 도는 각도(도)다. pitch와 roll은 부호가 반대다(Rotator.h).
struct RigAxisAngles {
    double degrees[3];

    explicit constexpr RigAxisAngles(const Rotator<double>& angles) noexcept
        : degrees{-angles.roll, -angles.pitch, angles.yaw} {
    }

    constexpr Rotator<double> ToRotator() const noexcept {
        return Rotator<double>(-degrees[1], degrees[2], -degrees[0]);
    }
};

Vec3d UnitAxis(uint32 axis) noexcept {
    return Vec3d(axis == 0 ? 1.0 : 0.0, axis == 1 ? 1.0 : 0.0, axis == 2 ? 1.0 : 0.0);
}

Quatd AxisRotation(uint32 axis, double degrees) noexcept {
    return Quatd::FromUnitAxisAngle(UnitAxis(axis),
                                    math::DegreesToRadians(math::Fmod(degrees, 720.0)));
}

double ToDegrees(double radians) noexcept {
    return radians * (180.0 / math::Pi<double>);
}

double NearestTurn(double degrees, double reference) noexcept {
    return degrees + 360.0 * math::Round((reference - degrees) / 360.0);
}

} // namespace

Quatd RigRotationFromAngles(const Rotator<double>& angles, RigRotationOrder order) noexcept {
    const RigAxisOrder axes = AxisOrderOf(order);
    const RigAxisAngles around(angles);
    return AxisRotation(axes.last, around.degrees[axes.last]) *
           AxisRotation(axes.middle, around.degrees[axes.middle]) *
           AxisRotation(axes.first, around.degrees[axes.first]);
}

Rotator<double> RigAnglesFromRotation(const Quatd& rotation, RigRotationOrder order,
                                      const Rotator<double>& previous) noexcept {
    const RigAxisOrder axes = AxisOrderOf(order);
    const RigAxisAngles near(previous);
    const Vec3d first = rotation.RotateVector(UnitAxis(axes.first));
    const Vec3d middle = rotation.RotateVector(UnitAxis(axes.middle));
    const Vec3d last = rotation.RotateVector(UnitAxis(axes.last));
    const double cosine =
        math::Sqrt(math::Square(first[axes.first]) + math::Square(first[axes.middle]));
    const double middleAngle = ToDegrees(math::Atan2(-axes.parity * first[axes.last], cosine));

    RigAxisAngles result(previous);
    if (cosine < GimbalCosine) {
        const Quatd rest =
            rotation * AxisRotation(axes.first, near.degrees[axes.first]).Conjugate();
        const Vec3d turned = rest.RotateVector(UnitAxis(axes.middle));
        const double lastAngle =
            ToDegrees(math::Atan2(-axes.parity * turned[axes.first], turned[axes.middle]));
        result.degrees[axes.middle] = NearestTurn(middleAngle, near.degrees[axes.middle]);
        result.degrees[axes.last] = NearestTurn(lastAngle, near.degrees[axes.last]);
        return result.ToRotator();
    }

    const double firstAngle =
        ToDegrees(math::Atan2(axes.parity * middle[axes.last], last[axes.last]));
    const double lastAngle =
        ToDegrees(math::Atan2(axes.parity * first[axes.middle], first[axes.first]));

    // 같은 회전을 내는 각도는 두 벌이고, 저마다 바퀴 수가 다르다.
    const double candidates[2][3] = {{firstAngle, middleAngle, lastAngle},
                                     {firstAngle + 180.0, 180.0 - middleAngle, lastAngle + 180.0}};
    const uint32 order3[3] = {axes.first, axes.middle, axes.last};
    double nearest = 0.0;
    for (uint32 candidate = 0; candidate < 2; ++candidate) {
        double turned[3];
        double distance = 0.0;
        for (uint32 index = 0; index < 3; ++index) {
            const double reference = near.degrees[order3[index]];
            turned[index] = NearestTurn(candidates[candidate][index], reference);
            distance += math::Abs(turned[index] - reference);
        }

        if (candidate == 0 || distance < nearest) {
            nearest = distance;
            for (uint32 index = 0; index < 3; ++index) {
                result.degrees[order3[index]] = turned[index];
            }
        }
    }

    return result.ToRotator();
}

} // namespace rocks
