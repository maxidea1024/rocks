#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 끄는 동안 섹션과 이벤트의 시간을 어느 값으로
// 보일지다(Docs/Design/AnimationComposition 13.14.4절).
enum class AnimationCompositionShownTimes : uint8 {
    // 고친 값이다(Draft).
    Edited,
    // 에셋에 있는 값이다(Stored). 세그먼트의 앞 끝을 자르는 동안에는 놓을 때까지 뒤 끝과 나머지
    // 항목이 제자리에 있다.
    Stored,
};

} // namespace rocks::editor
