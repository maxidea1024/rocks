#pragma once

#include <Base/Types.h>

namespace rocks::ui::gallery {

// 자산 보기 정렬 열이다(Docs/Design/UiToolkit 26.12절 — 목록 보기 열 머리 Name·Type·Path).
enum class BrowserSortColumn : uint8 {
    Name,
    Type,
    Path
};

} // namespace rocks::ui::gallery
