#pragma once

#include <Meta/Annotations.h>
#include <UiCore/StackLayout.h>

namespace rocks::ui {

// Element 층 StackAlignment에 대응하는 Widget 속성용 리플렉션 enum이다(UE EHorizontalAlignment). 값
// 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetHorizontalAlignment : uint8 {
    Fill = 0,
    Left = 1,
    Center = 2,
    Right = 3,
};

static_assert(static_cast<uint8>(WidgetHorizontalAlignment::Fill) ==
                  static_cast<uint8>(StackAlignment::Fill),
              "WidgetHorizontalAlignment::Fill must match StackAlignment::Fill");
static_assert(static_cast<uint8>(WidgetHorizontalAlignment::Left) ==
                  static_cast<uint8>(StackAlignment::Start),
              "WidgetHorizontalAlignment::Left must match StackAlignment::Start");
static_assert(static_cast<uint8>(WidgetHorizontalAlignment::Center) ==
                  static_cast<uint8>(StackAlignment::Center),
              "WidgetHorizontalAlignment::Center must match StackAlignment::Center");
static_assert(static_cast<uint8>(WidgetHorizontalAlignment::Right) ==
                  static_cast<uint8>(StackAlignment::End),
              "WidgetHorizontalAlignment::Right must match StackAlignment::End");

// Element 층 값과 바꾼다.
constexpr WidgetHorizontalAlignment ToWidgetHorizontalAlignment(StackAlignment value) noexcept {
    return static_cast<WidgetHorizontalAlignment>(value);
}

constexpr StackAlignment ToElement(WidgetHorizontalAlignment value) noexcept {
    return static_cast<StackAlignment>(value);
}

} // namespace rocks::ui
