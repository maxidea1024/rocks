#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 시간 눈금 줄에서 포인터가 잡는 자리다.
enum class TimeRulerPart : uint8 {
    // 요소 밖이다.
    None,
    Ruler,
    Playhead,
    PlayStart,
    PlayEnd,
    SelectionStart,
    SelectionEnd,
};

} // namespace rocks::ui
