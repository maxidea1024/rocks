#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 열 정렬 상태다(UE EColumnSortMode — Docs/Design/UiToolkit 26.5절).
enum class ColumnSortMode : uint8 {
    None,
    Ascending,
    Descending
};

} // namespace rocks::ui
