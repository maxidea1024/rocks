#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 표 열 정렬이다(Docs/Design/UiToolkit 28.3절 — GFM 구분 줄 ":--"·":-:"·"--:", 없으면 Default는
// 왼쪽으로 그린다).
enum class MarkdownAlignment : uint8 {
    Default,
    Left,
    Center,
    Right
};

} // namespace rocks::ui
