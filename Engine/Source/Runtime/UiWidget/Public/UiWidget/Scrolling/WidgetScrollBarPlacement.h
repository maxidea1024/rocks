#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Scrolling/ScrollBarPlacement.h>

namespace rocks::ui {

// Element 층 ScrollBarPlacement에 대응하는 Widget 속성용 리플렉션 enum이다(Rocks 고유). 값 번호가
// Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetScrollBarPlacement : uint8 {
    Reserve = 0,
    Overlay = 1,
};

static_assert(static_cast<uint8>(WidgetScrollBarPlacement::Reserve) ==
                  static_cast<uint8>(ScrollBarPlacement::Reserve),
              "WidgetScrollBarPlacement::Reserve must match ScrollBarPlacement::Reserve");
static_assert(static_cast<uint8>(WidgetScrollBarPlacement::Overlay) ==
                  static_cast<uint8>(ScrollBarPlacement::Overlay),
              "WidgetScrollBarPlacement::Overlay must match ScrollBarPlacement::Overlay");

// Element 층 값과 바꾼다.
constexpr WidgetScrollBarPlacement ToWidgetScrollBarPlacement(ScrollBarPlacement value) noexcept {
    return static_cast<WidgetScrollBarPlacement>(value);
}

constexpr ScrollBarPlacement ToElement(WidgetScrollBarPlacement value) noexcept {
    return static_cast<ScrollBarPlacement>(value);
}

} // namespace rocks::ui
