#pragma once

#include <Meta/Annotations.h>
#include <UiCore/StackLayout.h>

namespace rocks::ui {

// Element 층 StackAlignment에 대응하는 Widget 속성용 리플렉션 enum이다(UE EVerticalAlignment). 값
// 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetVerticalAlignment : uint8 {
    Fill = 0,
    Top = 1,
    Center = 2,
    Bottom = 3,
};

static_assert(static_cast<uint8>(WidgetVerticalAlignment::Fill) ==
                  static_cast<uint8>(StackAlignment::Fill),
              "WidgetVerticalAlignment::Fill must match StackAlignment::Fill");
static_assert(static_cast<uint8>(WidgetVerticalAlignment::Top) ==
                  static_cast<uint8>(StackAlignment::Start),
              "WidgetVerticalAlignment::Top must match StackAlignment::Start");
static_assert(static_cast<uint8>(WidgetVerticalAlignment::Center) ==
                  static_cast<uint8>(StackAlignment::Center),
              "WidgetVerticalAlignment::Center must match StackAlignment::Center");
static_assert(static_cast<uint8>(WidgetVerticalAlignment::Bottom) ==
                  static_cast<uint8>(StackAlignment::End),
              "WidgetVerticalAlignment::Bottom must match StackAlignment::End");

// Element 층 값과 바꾼다.
constexpr WidgetVerticalAlignment ToWidgetVerticalAlignment(StackAlignment value) noexcept {
    return static_cast<WidgetVerticalAlignment>(value);
}

constexpr StackAlignment ToElement(WidgetVerticalAlignment value) noexcept {
    return static_cast<StackAlignment>(value);
}

} // namespace rocks::ui
