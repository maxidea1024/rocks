#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/Name.h>
#include <MotionWarping/MotionWarpRuleEffect.h>
#include <MotionWarpingWorld/MotionWarpCondition.h>

namespace rocks::detail {

// 목표 하나에 단 규칙이다(Docs/Design/MotionWarping 2.4절). 조건이 모두 맞으면 effect를 적용한다.
struct MotionWarpTargetRule {
    explicit MotionWarpTargetRule(Allocator& allocator) noexcept : conditions(allocator) {
    }

    Name target;
    MotionWarpRuleEffect effect = MotionWarpRuleEffect::StopFollowing;
    Array<MotionWarpCondition> conditions;
    // 마지막으로 보았을 때 맞았다. 조건의 margin이 본다.
    bool isMet = false;
};

} // namespace rocks::detail
