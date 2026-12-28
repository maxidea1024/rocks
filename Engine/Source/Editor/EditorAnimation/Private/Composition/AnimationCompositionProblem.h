#pragma once

#include "../Timeline/AnimationTimelineItem.h"

#include <Animation/Composition/AnimationCompositionValidation.h>

namespace rocks::editor {

// 문제 하나와 그것이 있는 곳이다(Docs/Design/AnimationComposition 13.14.3절).
struct AnimationCompositionProblem {
    AnimationCompositionDiagnostic diagnostic{};
    // 줄, 세그먼트, 섹션, 이벤트, 커브의 문제면 그 종류와 번호다. 진단의 index는 읽을 때의 자리라
    // 끄는 동안 어긋난다. 클립의 문제와 나머지는 None이다.
    AnimationTimelineItemKind kind = AnimationTimelineItemKind::None;
    uint32 number = 0;
};

} // namespace rocks::editor
