#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Scrolling/ScrollAlignment.h>

namespace rocks::ui {

// Element 층 ScrollIntoViewAlignment에 대응하는 Widget 속성용 리플렉션 enum이다(UE
// EScrollIntoViewAlignment). 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절
// Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetScrollIntoViewAlignment : uint8 {
    Nearest = 0,
    Start = 1,
    Center = 2,
    End = 3,
};

static_assert(static_cast<uint8>(WidgetScrollIntoViewAlignment::Nearest) ==
                  static_cast<uint8>(ScrollIntoViewAlignment::Nearest),
              "WidgetScrollIntoViewAlignment::Nearest must match ScrollIntoViewAlignment::Nearest");
static_assert(static_cast<uint8>(WidgetScrollIntoViewAlignment::Start) ==
                  static_cast<uint8>(ScrollIntoViewAlignment::Start),
              "WidgetScrollIntoViewAlignment::Start must match ScrollIntoViewAlignment::Start");
static_assert(static_cast<uint8>(WidgetScrollIntoViewAlignment::Center) ==
                  static_cast<uint8>(ScrollIntoViewAlignment::Center),
              "WidgetScrollIntoViewAlignment::Center must match ScrollIntoViewAlignment::Center");
static_assert(static_cast<uint8>(WidgetScrollIntoViewAlignment::End) ==
                  static_cast<uint8>(ScrollIntoViewAlignment::End),
              "WidgetScrollIntoViewAlignment::End must match ScrollIntoViewAlignment::End");

// Element 층 값과 바꾼다.
constexpr WidgetScrollIntoViewAlignment
ToWidgetScrollIntoViewAlignment(ScrollIntoViewAlignment value) noexcept {
    return static_cast<WidgetScrollIntoViewAlignment>(value);
}

constexpr ScrollIntoViewAlignment ToElement(WidgetScrollIntoViewAlignment value) noexcept {
    return static_cast<ScrollIntoViewAlignment>(value);
}

} // namespace rocks::ui
