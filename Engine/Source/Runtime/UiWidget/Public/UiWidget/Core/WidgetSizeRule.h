#pragma once

#include <Meta/Annotations.h>
#include <UiCore/StackLayout.h>

namespace rocks::ui {

// Element 층 StackSizeRule에 대응하는 Widget 속성용 리플렉션 enum이다(UE ESlateSizeRule). 값 번호가
// Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetSizeRule : uint8 {
    Auto = 0,
    Fill = 1,
    FillContent = 2,
};

static_assert(static_cast<uint8>(WidgetSizeRule::Auto) == static_cast<uint8>(StackSizeRule::Auto),
              "WidgetSizeRule::Auto must match StackSizeRule::Auto");
static_assert(static_cast<uint8>(WidgetSizeRule::Fill) == static_cast<uint8>(StackSizeRule::Fill),
              "WidgetSizeRule::Fill must match StackSizeRule::Fill");
static_assert(static_cast<uint8>(WidgetSizeRule::FillContent) ==
                  static_cast<uint8>(StackSizeRule::FillContent),
              "WidgetSizeRule::FillContent must match StackSizeRule::FillContent");

// Element 층 값과 바꾼다.
constexpr WidgetSizeRule ToWidgetSizeRule(StackSizeRule value) noexcept {
    return static_cast<WidgetSizeRule>(value);
}

constexpr StackSizeRule ToElement(WidgetSizeRule value) noexcept {
    return static_cast<StackSizeRule>(value);
}

} // namespace rocks::ui
