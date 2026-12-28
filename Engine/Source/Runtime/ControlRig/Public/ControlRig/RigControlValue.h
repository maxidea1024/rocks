#pragma once

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <ControlRig/RigControlType.h>
#include <Core/Math/MathUtility.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>

namespace rocks {

// 컨트롤의 값이다. 수 아홉 개까지이고, 뜻은 컨트롤의 종류가 정한다(UE FRigControlValue).
// Rotator는 pitch, yaw, roll의 차례이고 Transform은 이동, 각도, 크기의 차례다. 각도는 한 바퀴를
// 넘을 수 있다.
//
//   hierarchy.SetControlValue(lid, RigControlValue::FromFloat(12.0));
//   const double open = hierarchy.ControlValue(lid).AsFloat();
struct RigControlValue {
    static constexpr uint32 MaxNumbers = RigControlNumberCount(RigControlType::Transform);

    double numbers[MaxNumbers] = {};

    static constexpr RigControlValue FromBool(bool value) noexcept {
        return FromFloat(value ? 1.0 : 0.0);
    }

    static constexpr RigControlValue FromInt(int32 value) noexcept {
        return FromFloat(static_cast<double>(value));
    }

    static constexpr RigControlValue FromFloat(double value) noexcept {
        RigControlValue result;
        result.numbers[0] = value;
        return result;
    }

    static constexpr RigControlValue FromVec2(const Vec2d& value) noexcept {
        RigControlValue result;
        result.numbers[0] = value.x;
        result.numbers[1] = value.y;
        return result;
    }

    static constexpr RigControlValue FromVec3(const Vec3d& value) noexcept {
        RigControlValue result;
        result.SetVec3(0, value);
        return result;
    }

    static constexpr RigControlValue FromRotator(const Rotator<double>& value) noexcept {
        RigControlValue result;
        result.SetRotator(0, value);
        return result;
    }

    static constexpr RigControlValue FromTransform(const Vec3d& translation,
                                                   const Rotator<double>& rotation,
                                                   const Vec3d& scale) noexcept {
        RigControlValue result;
        result.SetVec3(0, translation);
        result.SetRotator(3, rotation);
        result.SetVec3(6, scale);
        return result;
    }

    constexpr bool AsBool() const noexcept {
        return numbers[0] > 0.0;
    }

    // 가까운 정수다. int32를 넘으면 끝값이다.
    int32 AsInt() const noexcept {
        return math::RoundToInt32(math::Clamp(numbers[0],
                                              static_cast<double>(NumericLimits<int32>::Min()),
                                              static_cast<double>(NumericLimits<int32>::Max())));
    }

    constexpr double AsFloat() const noexcept {
        return numbers[0];
    }

    constexpr Vec2d AsVec2() const noexcept {
        return Vec2d(numbers[0], numbers[1]);
    }

    // first는 첫 수의 번호다. Transform의 이동은 0, 크기는 6이다.
    constexpr Vec3d AsVec3(uint32 first = 0) const noexcept {
        return Vec3d(numbers[first], numbers[first + 1], numbers[first + 2]);
    }

    // Transform의 각도는 3이다.
    constexpr Rotator<double> AsRotator(uint32 first = 0) const noexcept {
        return Rotator<double>(numbers[first], numbers[first + 1], numbers[first + 2]);
    }

    constexpr void SetVec3(uint32 first, const Vec3d& value) noexcept {
        numbers[first] = value.x;
        numbers[first + 1] = value.y;
        numbers[first + 2] = value.z;
    }

    constexpr void SetRotator(uint32 first, const Rotator<double>& value) noexcept {
        numbers[first] = value.pitch;
        numbers[first + 1] = value.yaw;
        numbers[first + 2] = value.roll;
    }

    friend constexpr bool operator==(const RigControlValue&,
                                     const RigControlValue&) noexcept = default;
};

} // namespace rocks
