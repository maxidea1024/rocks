#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 찾은 자리로 옮기는 방향이다(CodeView::SelectMatch).
enum class CodeSearchStep : uint8 {
    // 선택 처음부터 보아 첫 자리다. 이미 고른 자리면 그대로다.
    Nearest,
    Next,
    Previous
};

} // namespace rocks::ui
