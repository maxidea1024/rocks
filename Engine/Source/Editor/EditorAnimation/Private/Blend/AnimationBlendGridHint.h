#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 격자 화면의 상태 줄이 알릴 조작이다(Docs/Design/AnimationBlend 10.5.2절).
enum class AnimationBlendGridHint : uint8 {
    // 읽기 전용이다.
    None,
    // 표본을 고르고 끌 수 있다(미리 보기 점이 없을 때).
    Select,
    // 미리 보기 점을 옮길 수 있다.
    Preview,
    // 포인터가 표본 위에 있다.
    Sample,
    // 표본을 끌고 있다.
    MoveSample,
    // 미리 보기 점을 끌고 있다.
    MovePreview
};

} // namespace rocks::editor
