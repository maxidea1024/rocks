#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks {

// 목표의 값이 놓인 공간이다(Docs/Design/IkRig 2.3절 — UE EIKRigGoalSpace).
ROCKS_ENUM(ScriptType)
enum class IkGoalSpace : uint8 {
    // 메시 기준이다.
    Component,
    // 입력 pose의 본에서 벗어난 만큼이다. 위치는 메시의 축으로 더하고, 회전은 본의 회전에 앞에서
    // 곱한다.
    Additive,
    World,
};

inline constexpr uint32 IkGoalSpaceCount = 3;

} // namespace rocks
