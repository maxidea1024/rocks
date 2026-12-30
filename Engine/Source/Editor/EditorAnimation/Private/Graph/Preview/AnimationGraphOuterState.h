#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 미리 보기를 바깥 그래프 안에서 하는지와, 하지 못하는 까닭이다(Docs/Design/AnimationGraph 27.5절).
enum class AnimationGraphOuterState : uint8 {
    // 바깥 그래프를 고르지 않았다.
    Alone,
    // 바깥 그래프를 재생하고 고른 Layer에 이 그래프를 넣는다.
    Ready,
    Unreadable,
    // 컴파일한 판이 없다.
    NoProgram,
    // 고른 이름의 Layer 노드가 없거나 고르지 않았다.
    NoLayer,
    // 그 Layer까지의 경로가 이 그래프나 이 그래프가 부르는 그래프를 지난다.
    Recursive
};

} // namespace rocks::editor
