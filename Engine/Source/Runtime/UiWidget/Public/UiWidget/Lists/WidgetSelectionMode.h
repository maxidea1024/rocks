#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Lists/ListView.h>

namespace rocks::ui {

// Element 층 ListSelectionMode에 대응하는 Widget 속성용 리플렉션 enum이다(UE ESelectionMode). 값
// 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetSelectionMode : uint8 {
    None = 0,
    Single = 1,
    SingleToggle = 2,
    Multi = 3,
};

static_assert(static_cast<uint8>(WidgetSelectionMode::None) ==
                  static_cast<uint8>(ListSelectionMode::None),
              "WidgetSelectionMode::None must match ListSelectionMode::None");
static_assert(static_cast<uint8>(WidgetSelectionMode::Single) ==
                  static_cast<uint8>(ListSelectionMode::Single),
              "WidgetSelectionMode::Single must match ListSelectionMode::Single");
static_assert(static_cast<uint8>(WidgetSelectionMode::SingleToggle) ==
                  static_cast<uint8>(ListSelectionMode::SingleToggle),
              "WidgetSelectionMode::SingleToggle must match ListSelectionMode::SingleToggle");
static_assert(static_cast<uint8>(WidgetSelectionMode::Multi) ==
                  static_cast<uint8>(ListSelectionMode::Multi),
              "WidgetSelectionMode::Multi must match ListSelectionMode::Multi");

// Element 층 값과 바꾼다.
constexpr WidgetSelectionMode ToWidgetSelectionMode(ListSelectionMode value) noexcept {
    return static_cast<WidgetSelectionMode>(value);
}

constexpr ListSelectionMode ToElement(WidgetSelectionMode value) noexcept {
    return static_cast<ListSelectionMode>(value);
}

} // namespace rocks::ui
