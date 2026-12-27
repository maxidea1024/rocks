#pragma once

#include <Base/Types.h>

namespace rocks {

// step의 목록에 있어야 하는 대상 사슬이다(RetargetChainEdit::Rows).
enum class RetargetChainRows : uint8 {
    // 대상 rig의 모든 사슬이다.
    All,
    // 목표를 만들 수 있는 사슬이다. 사슬에 적은 목표가 IK step의 rig에 있다.
    WithGoal,
    // WithGoal 가운데 원본 사슬의 짝이 있는 것이다.
    MappedWithGoal,
};

} // namespace rocks
