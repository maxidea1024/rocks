#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::ui {

// Element 층 ListRowHeightMode에 대응하는 Widget 속성용 리플렉션 enum이다. 값 번호가 Element 층과
// 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식). Fixed는 모든 줄이 rowHeight이고,
// Measured는 줄마다 내용 높이를 잰다(UE UListView의 항목 높이와 같다).
ROCKS_ENUM(ScriptType)
enum class WidgetListRowHeightMode : uint8 {
    Fixed = 0,
    Measured = 1,
};

static_assert(static_cast<uint8>(WidgetListRowHeightMode::Fixed) ==
                  static_cast<uint8>(ListRowHeightMode::Fixed),
              "WidgetListRowHeightMode::Fixed must match ListRowHeightMode::Fixed");
static_assert(static_cast<uint8>(WidgetListRowHeightMode::Measured) ==
                  static_cast<uint8>(ListRowHeightMode::Measured),
              "WidgetListRowHeightMode::Measured must match ListRowHeightMode::Measured");

// Element 층 값과 바꾼다.
constexpr WidgetListRowHeightMode ToWidgetListRowHeightMode(ListRowHeightMode value) noexcept {
    return static_cast<WidgetListRowHeightMode>(value);
}

constexpr ListRowHeightMode ToElement(WidgetListRowHeightMode value) noexcept {
    return static_cast<ListRowHeightMode>(value);
}

} // namespace rocks::ui
