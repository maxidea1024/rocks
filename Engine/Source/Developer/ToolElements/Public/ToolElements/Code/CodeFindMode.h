#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 코드 편집기 위쪽 칸에 보이는 것이다(CodeEditor).
enum class CodeFindMode : uint8 {
    Closed,
    Find,
    // 찾기와 바꾸기다.
    Replace,
    GoToLine
};

} // namespace rocks::ui
