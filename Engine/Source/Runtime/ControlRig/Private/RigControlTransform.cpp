#include "RigControlTransform.h"

#include <ControlRig/RigAngles.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Vector3.h>

namespace rocks {

namespace {

// 축에 수직인 평면의 두 축이다. 번호가 작은 축이 먼저다.
struct RigControlPlane {
    uint32 first;
    uint32 second;
};

constexpr RigControlPlane PlaneOf(RigControlAxis axis) noexcept {
    switch (axis) {
    case RigControlAxis::X:
        return {1, 2};
    case RigControlAxis::Y:
        return {0, 2};
    case RigControlAxis::Z:
        return {0, 1};
    }

    return {1, 2};
}

constexpr Vec3d AlongAxis(uint32 axis, double distance) noexcept {
    return Vec3d(axis == 0 ? distance : 0.0, axis == 1 ? distance : 0.0,
                 axis == 2 ? distance : 0.0);
}

} // namespace

Transform3d RigControlToTransform(const RigControlSettings& settings,
                                  const RigControlValue& value) noexcept {
    Transform3d result;
    const uint32 axis = static_cast<uint32>(settings.primaryAxis);
    switch (settings.type) {
    case RigControlType::Bool:
        result.translation = Vec3d(value.AsBool() ? 1.0 : 0.0, 0.0, 0.0);
        break;
    case RigControlType::Int:
        result.translation = AlongAxis(axis, static_cast<double>(value.AsInt()));
        break;
    case RigControlType::Float:
        result.translation = AlongAxis(axis, value.AsFloat());
        break;
    case RigControlType::ScaleFloat:
        result.scale = Vec3d::Splat(value.AsFloat());
        break;
    case RigControlType::Vec2: {
        const RigControlPlane plane = PlaneOf(settings.primaryAxis);
        result.translation =
            AlongAxis(plane.first, value.numbers[0]) + AlongAxis(plane.second, value.numbers[1]);
        break;
    }
    case RigControlType::Position:
        result.translation = value.AsVec3();
        break;
    case RigControlType::Scale:
        result.scale = value.AsVec3();
        break;
    case RigControlType::Rotator:
        result.rotation = RigRotationFromAngles(value.AsRotator(), settings.rotationOrder);
        break;
    case RigControlType::Transform:
        result.translation = value.AsVec3();
        result.rotation = RigRotationFromAngles(
            value.AsRotator(RigControlAngleIndex(settings.type)), settings.rotationOrder);
        result.scale = value.AsVec3(6);
        break;
    }

    return result;
}

RigControlValue RigControlFromTransform(const RigControlSettings& settings,
                                        const Transform3d& local,
                                        const Rotator<double>& previous) noexcept {
    return RigControlFromAngles(
        settings, local,
        HasRigControlAngles(settings.type)
            ? RigAnglesFromRotation(local.rotation, settings.rotationOrder, previous)
            : previous);
}

RigControlValue RigControlFromAngles(const RigControlSettings& settings, const Transform3d& local,
                                     const Rotator<double>& angles) noexcept {
    const uint32 axis = static_cast<uint32>(settings.primaryAxis);
    switch (settings.type) {
    case RigControlType::Bool:
        return RigControlValue::FromBool(local.translation.x > math::SmallNumber<double>);
    case RigControlType::Int:
        return RigControlValue::FromInt(
            RigControlValue::FromFloat(local.translation[axis]).AsInt());
    case RigControlType::Float:
        return RigControlValue::FromFloat(local.translation[axis]);
    case RigControlType::ScaleFloat:
        return RigControlValue::FromFloat(local.scale.x);
    case RigControlType::Vec2: {
        const RigControlPlane plane = PlaneOf(settings.primaryAxis);
        return RigControlValue::FromVec2(
            Vec2d(local.translation[plane.first], local.translation[plane.second]));
    }
    case RigControlType::Position:
        return RigControlValue::FromVec3(local.translation);
    case RigControlType::Scale:
        return RigControlValue::FromVec3(local.scale);
    case RigControlType::Rotator:
        return RigControlValue::FromRotator(angles);
    case RigControlType::Transform:
        return RigControlValue::FromTransform(local.translation, angles, local.scale);
    }

    return RigControlValue();
}

} // namespace rocks
