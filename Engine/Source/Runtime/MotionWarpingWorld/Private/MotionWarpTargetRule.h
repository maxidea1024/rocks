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
    // 이번 진행에서 맞았다. 보지 않았으면 거짓이다.
    bool isMet = false;
    // 바로 앞 진행의 isMet이다. 조건의 margin이 본다.
    bool wasMet = false;
};

} // namespace rocks::detail
