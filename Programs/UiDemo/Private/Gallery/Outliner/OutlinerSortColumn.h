#pragma once

#include <Base/Types.h>

namespace rocks::ui::gallery {

// Outliner 정렬 기준 열이다(Docs/Design/UiToolkit 26.11절 — UE 기본은 Item Label 오름차순).
enum class OutlinerSortColumn : uint8 {
    Label,
    Type
};

} // namespace rocks::ui::gallery
