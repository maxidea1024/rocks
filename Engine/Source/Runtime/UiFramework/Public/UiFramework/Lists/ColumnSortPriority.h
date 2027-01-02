#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 여러 열로 정렬할 때의 차례다(UE EColumnSortPriority — Docs/Design/UiToolkit 26.5절). 주 정렬이
// 같은 행끼리 보조 정렬로 가른다.
enum class ColumnSortPriority : uint8 {
    Primary,
    Secondary
};

} // namespace rocks::ui
