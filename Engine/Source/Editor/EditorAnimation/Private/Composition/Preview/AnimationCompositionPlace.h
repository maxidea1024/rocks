#pragma once

#include <AnimationRuntime/Composition/AnimationCompositionTimelineSection.h>
#include <Base/Types.h>

namespace rocks::editor {

// 미리 보기의 자리다(Docs/Design/AnimationComposition 13.15.4절). 두 섹션이 만나는 시간은
// 시간만으로 어느 쪽인지 알 수 없어 섹션을 함께 둔다.
struct AnimationCompositionPlace {
    // 놓인 순서의 섹션 번호다. 아직 모르면 AnimationCompositionNoSection이다.
    uint32 section = AnimationCompositionNoSection;
    // 타임라인의 시간(초)이다.
    float time = 0.0f;

    friend bool operator==(const AnimationCompositionPlace&,
                           const AnimationCompositionPlace&) noexcept = default;
};

} // namespace rocks::editor
