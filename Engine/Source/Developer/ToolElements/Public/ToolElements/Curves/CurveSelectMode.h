#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 새로 고른 것을 앞 선택과 합치는 방식이다(Docs/Design/UiToolkit 53.12.4절).
enum class CurveSelectMode : uint8 {
    // 앞 선택을 지우고 고른다.
    Replace,
    // 더한다(Shift).
    Add,
    // 있으면 빼고 없으면 더한다(Ctrl).
    Toggle,
    // 뺀다(Alt).
    Remove,
};

} // namespace rocks::ui
