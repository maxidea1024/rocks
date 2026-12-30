#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// rig 그래프의 핀이 나르는 값의 타입이다(Docs/Design/ControlRig 3.1절). 번호는 저장하는 값이라
// 바꾸지 않는다.
ROCKS_ENUM()
enum class RigValueType : uint8 {
    Bool = 0,
    Int = 1,
    Float = 2,
    Name = 3,
    Vec2 = 4,
    Vec3 = 5,
    Rotator = 6,
    Quaternion = 7,
    Transform = 8,
    Color = 9,
    // rig 요소다. RigElementRef로 읽는다.
    Element = 10,
    // int32로 읽는다. 어느 열거형인지는 핀이 정한다.
    Enum = 11,
    // 요소 하나의 자세다. RigPoseItem으로 읽는다. 상수와 에셋의 메타데이터로는 적을 수 없다.
    PoseItem = 12
};

inline constexpr uint32 RigValueTypeCount = 13;

} // namespace rocks
