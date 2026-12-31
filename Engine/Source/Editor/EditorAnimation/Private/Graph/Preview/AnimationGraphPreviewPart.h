#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 미리 보기의 두 그래프다(Docs/Design/AnimationGraph 27.5절). 파라미터의 묶음과 경로는 저마다의
// 것이다.
enum class AnimationGraphPreviewPart : uint8 {
    // 창의 그래프다.
    Own,
    // Preview In에 고른 바깥 그래프다.
    Outer
};

} // namespace rocks::editor
