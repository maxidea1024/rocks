#include "AnimationBudgetEntry.h"

#include <Base/NumericLimits.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

void AnimationBudgetEntry::BeginGather() noexcept {
    // 가장 큰 것과 하나라도 참인 것을 모으므로 가장 작은 값과 거짓에서 시작한다.
    priority = {};
    priority.significance = NumericLimits<float>::Lowest();
    priority.prefersInterpolation = false;
    presence = AnimationBudgetPresence::Absent;
    costMs = 0.0f;
    isMeasured = false;
    canReduceWork = false;
}

void AnimationBudgetEntry::Gather(const AnimationBudgetMember& member) noexcept {
    const AnimationBudgetPriority& other = member.priority;
    priority.significance = math::Max(priority.significance, other.significance);
    priority.neverSkip |= other.neverSkip;
    priority.updateOffScreen |= other.updateOffScreen;
    priority.prefersInterpolation |= other.prefersInterpolation;
    if (member.canReduceWork) {
        priority.allowReducedWork &= other.allowReducedWork;
        canReduceWork = true;
    }

    presence = presence < member.presence ? member.presence : presence;
    if (member.isMeasured) {
        costMs += member.costMs;
        isMeasured = true;
    }

    poseRequested |= member.poseRequested;
}

} // namespace rocks
