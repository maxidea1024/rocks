#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 테마 막대 입력 팝업이 하는 일이다(Docs/Design/UiToolkit 25.7절 — 테마 이름 바꾸기·견본 레이블).
enum class ColorThemeEntryKind : uint8 {
    RenameTheme,
    ColorLabel
};

} // namespace rocks::ui
