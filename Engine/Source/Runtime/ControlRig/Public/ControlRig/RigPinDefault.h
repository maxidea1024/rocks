#pragma once

#include <Base/Types.h>
#include <ControlRig/RigElementKind.h>
#include <ControlRig/RigValueType.h>
#include <Core/Math/Color.h>
#include <Core/Math/Rotator.h>
#include <Core/Math/Vector2.h>
#include <Core/Math/Vector3.h>
#include <Core/Text/StringView.h>

namespace rocks {

// 잇지 않은 입력 핀의 기본값이다. 노드의 서술은 정적 자료라 이름 pool이 없으므로 이름은 글자로
// 적는다. 수의 뜻은 ReadRigValue와 같다. Name은 name만 쓰고, Element는 numbers[0]이 종류이고 name이
// 이름이다.
struct RigPinDefault {
    static constexpr uint32 MaxNumbers = 10;

    double numbers[MaxNumbers] = {};
    StringView name;

    constexpr RigPinDefault() noexcept = default;

    constexpr RigPinDefault(bool value) noexcept : numbers{value ? 1.0 : 0.0} {
    }

    constexpr RigPinDefault(int32 value) noexcept : numbers{static_cast<double>(value)} {
    }

    constexpr RigPinDefault(double value) noexcept : numbers{value} {
    }

    constexpr RigPinDefault(Vec2d value) noexcept : numbers{value.x, value.y} {
    }

    constexpr RigPinDefault(Vec3d value) noexcept : numbers{value.x, value.y, value.z} {
    }

    constexpr RigPinDefault(Rotator<double> value) noexcept
        : numbers{value.pitch, value.yaw, value.roll} {
    }

    constexpr RigPinDefault(const LinearColor& value) noexcept
        : numbers{value.r, value.g, value.b, value.a} {
    }

    constexpr RigPinDefault(StringView value) noexcept : name(value) {
    }

    // 글자 리터럴이다. 없으면 포인터를 받는 bool 생성자가 골라진다.
    constexpr RigPinDefault(const char* value) noexcept : name(value) {
    }

    // 예: RigInputPin("Hand", RigValueType::Element, {RigElementKind::Bone, "hand_r"})
    constexpr RigPinDefault(RigElementKind kind, StringView value) noexcept
        : numbers{static_cast<double>(kind)}, name(value) {
    }

    // type의 기본값이다. 사원수와 변환은 항등이다.
    static constexpr RigPinDefault Of(RigValueType type) noexcept {
        RigPinDefault value;
        if (type == RigValueType::Quaternion || type == RigValueType::Transform) {
            value.numbers[3] = 1.0;
        }

        if (type == RigValueType::Transform) {
            value.numbers[7] = 1.0;
            value.numbers[8] = 1.0;
            value.numbers[9] = 1.0;
        }

        return value;
    }

    // type의 1이다. 벡터와 색은 성분마다 1이고, 1이 없는 타입은 기본값이다.
    static constexpr RigPinDefault OneOf(RigValueType type) noexcept {
        RigPinDefault value = Of(type);
        uint32 count = 0;
        switch (type) {
        case RigValueType::Int:
        case RigValueType::Float:
            count = 1;
            break;
        case RigValueType::Vec2:
            count = 2;
            break;
        case RigValueType::Vec3:
            count = 3;
            break;
        case RigValueType::Color:
            count = 4;
            break;
        default:
            break;
        }

        for (uint32 index = 0; index < count; ++index) {
            value.numbers[index] = 1.0;
        }

        return value;
    }
};

} // namespace rocks
