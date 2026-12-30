#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Scrolling/ScrollBarVisibility.h>

namespace rocks::ui {

// Element 층 ScrollBarVisibility에 대응하는 Widget 속성용 리플렉션 enum이다(Rocks 고유 — UE는
// 막대에 일반 ESlateVisibility). 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절
// Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetScrollBarVisibility : uint8 {
    Auto = 0,
    Always = 1,
    HideWhenNotInUse = 2,
    OnHover = 3,
};

static_assert(static_cast<uint8>(WidgetScrollBarVisibility::Auto) ==
                  static_cast<uint8>(ScrollBarVisibility::Auto),
              "WidgetScrollBarVisibility::Auto must match ScrollBarVisibility::Auto");
static_assert(static_cast<uint8>(WidgetScrollBarVisibility::Always) ==
                  static_cast<uint8>(ScrollBarVisibility::Always),
              "WidgetScrollBarVisibility::Always must match ScrollBarVisibility::Always");
static_assert(
    static_cast<uint8>(WidgetScrollBarVisibility::HideWhenNotInUse) ==
        static_cast<uint8>(ScrollBarVisibility::HideWhenNotInUse),
    "WidgetScrollBarVisibility::HideWhenNotInUse must match ScrollBarVisibility::HideWhenNotInUse");
static_assert(static_cast<uint8>(WidgetScrollBarVisibility::OnHover) ==
                  static_cast<uint8>(ScrollBarVisibility::OnHover),
              "WidgetScrollBarVisibility::OnHover must match ScrollBarVisibility::OnHover");

// Element 층 값과 바꾼다.
constexpr WidgetScrollBarVisibility
ToWidgetScrollBarVisibility(ScrollBarVisibility value) noexcept {
    return static_cast<WidgetScrollBarVisibility>(value);
}

constexpr ScrollBarVisibility ToElement(WidgetScrollBarVisibility value) noexcept {
    return static_cast<ScrollBarVisibility>(value);
}

} // namespace rocks::ui
