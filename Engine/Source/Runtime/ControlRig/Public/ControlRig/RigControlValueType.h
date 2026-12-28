#pragma once

#include <Base/Types.h>
#include <ControlRig/RigValueType.h>
#include <Meta/Annotations.h>

namespace rocks {

// 컨트롤의 값을 읽고 쓰는 노드의 타입이다(Docs/Design/ControlRig 9.4절). 저장하는 값이라 번호를
// 바꾸지 않는다.
ROCKS_ENUM()
enum class RigControlValueType : uint8 {
    Bool = 0,
    Int = 1,
    // Float와 ScaleFloat 컨트롤이다.
    Float = 2,
    Vec2 = 3,
    // Position과 Scale 컨트롤이다.
    Vec3 = 4,
    // Rotator와 Transform 컨트롤의 각도다. 한 바퀴를 넘은 각도도 그대로다.
    Rotator = 5,
    // 어느 컨트롤이나 된다. 값을 local 변환으로 본다.
    Transform = 6
};

inline constexpr uint32 RigControlValueTypeCount = 7;

// 핀의 타입이다.
constexpr RigValueType RigPinValueTypeOf(RigControlValueType type) noexcept {
    constexpr RigValueType Types[RigControlValueTypeCount] = {
        RigValueType::Bool, RigValueType::Int,     RigValueType::Float,     RigValueType::Vec2,
        RigValueType::Vec3, RigValueType::Rotator, RigValueType::Transform,
    };
    return Types[static_cast<uint32>(type)];
}

} // namespace rocks
