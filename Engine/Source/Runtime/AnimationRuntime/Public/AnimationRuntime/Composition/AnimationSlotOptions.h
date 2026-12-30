#pragma once

namespace rocks {

class AnimationAttributeBlendModeTable;

// EvaluateAnimationSlot이 클립을 평가하는 방식이다.
struct AnimationSlotOptions {
    // 참이면 rootMotion.enable을 켠 클립의 root를 고정한다.
    bool extractRootMotion = false;
    // 애니메이션 속성을 섞는 방식이다. nullptr이면 모두 Blend다.
    const AnimationAttributeBlendModeTable* attributeModes = nullptr;
};

} // namespace rocks
