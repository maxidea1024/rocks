#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 쌓기·막대의 방향이다(UE EOrientation). Element는 세로 여부(bool)로 받는다(Docs/Design/UiToolkit
// 46.2절).
ROCKS_ENUM(ScriptType)
enum class WidgetOrientation : uint8 {
    Horizontal = 0,
    Vertical = 1,
};

constexpr bool IsVertical(WidgetOrientation value) noexcept {
    return value == WidgetOrientation::Vertical;
}

constexpr WidgetOrientation ToWidgetOrientation(bool vertical) noexcept {
    return vertical ? WidgetOrientation::Vertical : WidgetOrientation::Horizontal;
}

} // namespace rocks::ui
