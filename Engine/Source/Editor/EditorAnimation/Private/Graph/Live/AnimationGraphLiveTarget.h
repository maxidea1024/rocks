#pragma once

#include <Base/Types.h>

namespace rocks::editor {

// 그래프 창이 실행 상태를 보일 대상이다(Docs/Design/AnimationGraph 26.5절). 툴바의 콤보로 고른다.
enum class AnimationGraphLiveTarget : uint8 {
    // 보이지 않는다.
    None,
    // 이 창의 미리 보기 캐릭터다.
    Preview
};

} // namespace rocks::editor
