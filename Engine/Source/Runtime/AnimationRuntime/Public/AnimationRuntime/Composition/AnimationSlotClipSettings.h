#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionPlayBlend.h>
#include <Core/Text/Name.h>

namespace rocks {

// 클립 하나를 슬롯에 재생하는 자료의 설정이다(Docs/Design/AnimationComposition 6.10절).
struct AnimationSlotClipSettings {
    // 스켈레톤에 있는 슬롯이다.
    Name slot;
    AnimationCompositionPlayBlend blendIn;
    AnimationCompositionPlayBlend blendOut;
    // 반복 횟수다. 0보다 크고 유한하며 정수 부분이 uint32에 들어간다. 소수면 나머지만큼 더
    // 재생한다.
    float loopCount = 1.0f;
    // 블렌드 아웃을 시작하는 시간이다(4.1절 — 음수면 재생 끝과 함께 끝난다).
    float blendOutTriggerTime = -1.0f;
};

} // namespace rocks
