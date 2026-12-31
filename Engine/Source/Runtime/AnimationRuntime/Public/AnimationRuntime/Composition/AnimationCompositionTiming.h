#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionEventHit.h>
#include <AnimationRuntime/Composition/AnimationCompositionTimingKind.h>

namespace rocks {

// 컴포지션에서 일어나는 일 하나다(Docs/Design/AnimationComposition 13.16.5절).
struct AnimationCompositionTiming {
    AnimationCompositionTimingKind kind = AnimationCompositionTimingKind::Section;
    // Section이면 섹션의 번호다. 아니면 0이다.
    uint32 section = 0;
    // 이벤트면 그 이벤트다. 여러 조각이 이어진 구간이면 시작에는 첫 조각, 끝에는 마지막 조각이다.
    AnimationCompositionEventHit hit{};
    // 일어나는 타임라인 위치(초)다.
    float position = 0.0f;
};

} // namespace rocks
