#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 그래프의 핀으로 줄 수 있는 rig 변수의 타입이다(Docs/Design/ControlRig 11.7절). 번호는 저장하는
// 값이라 바꾸지 않는다.
ROCKS_ENUM()
enum class AnimationRigVariableType : uint8 {
    Bool = 0,
    Int = 1,
    Float = 2,
    Name = 3,
    Vec2 = 4,
    Vec3 = 5,
    // 아래 둘은 각도(도) 핀 하나다. X가 roll, Y가 pitch, Z가 yaw다.
    Rotator = 6,
    Quaternion = 7,
    // 이동, 회전, 크기의 세 핀이다.
    Transform = 8
};

inline constexpr uint32 AnimationRigVariableTypeCount = 9;

} // namespace rocks
