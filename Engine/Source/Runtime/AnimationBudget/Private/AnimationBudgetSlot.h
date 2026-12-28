#pragma once

#include "AnimationBudgetMember.h"

#include <Base/NumericLimits.h>
#include <Base/Types.h>
#include <Object/ObjectHandle.h>

namespace rocks {

// 등록된 컴포넌트 하나의 자리다. 번호는 등록을 풀 때까지 바뀌지 않는다.
struct AnimationBudgetSlot {
    static constexpr uint32 None = NumericLimits<uint32>::Max();

    // null이면 빈 자리다.
    ObjectHandle component;
    // 묶음을 이끄는 컴포넌트의 자리다. 혼자면 자기 자리이고, 배분에 넣지 않으면 None이다.
    uint32 root = None;
    // 묶음을 이끌면 그 묶음의 번호다.
    uint32 entry = None;
    // 빈 자리면 다음 빈 자리다.
    uint32 nextFree = None;
    // 화면에 마지막으로 있던 때다(배분기가 센 초). 없었으면 음수다.
    double seenSeconds = -1.0;
    // 이번 프레임의 입력이다.
    AnimationBudgetMember member;
    // Tick을 할 수 있는지다. 묶음을 이끄는 것이 할 수 없으면 묶음이 배분에서 빠진다.
    bool canTick = false;
    // 일을 줄이거나 되돌리라고 알려야 한다. 알릴 값은 wantsReducedWork다.
    bool hasNotice = false;
    bool wantsReducedWork = false;
};

} // namespace rocks
