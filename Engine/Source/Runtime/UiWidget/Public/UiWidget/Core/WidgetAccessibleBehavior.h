#pragma once

#include <Meta/Annotations.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// Element 층 AccessibleBehavior에 대응하는 Widget 속성용 리플렉션 enum이다(UE
// ESlateAccessibleBehavior). 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절
// Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetAccessibleBehavior : uint8 {
    Auto = 0,
    Custom = 1,
    Summary = 2,
    ToolTip = 3,
    Excluded = 4,
};

static_assert(static_cast<uint8>(WidgetAccessibleBehavior::Auto) ==
                  static_cast<uint8>(AccessibleBehavior::Auto),
              "WidgetAccessibleBehavior::Auto must match AccessibleBehavior::Auto");
static_assert(static_cast<uint8>(WidgetAccessibleBehavior::Custom) ==
                  static_cast<uint8>(AccessibleBehavior::Custom),
              "WidgetAccessibleBehavior::Custom must match AccessibleBehavior::Custom");
static_assert(static_cast<uint8>(WidgetAccessibleBehavior::Summary) ==
                  static_cast<uint8>(AccessibleBehavior::Summary),
              "WidgetAccessibleBehavior::Summary must match AccessibleBehavior::Summary");
static_assert(static_cast<uint8>(WidgetAccessibleBehavior::ToolTip) ==
                  static_cast<uint8>(AccessibleBehavior::ToolTip),
              "WidgetAccessibleBehavior::ToolTip must match AccessibleBehavior::ToolTip");
static_assert(static_cast<uint8>(WidgetAccessibleBehavior::Excluded) ==
                  static_cast<uint8>(AccessibleBehavior::Excluded),
              "WidgetAccessibleBehavior::Excluded must match AccessibleBehavior::Excluded");

// Element 층 값과 바꾼다.
constexpr WidgetAccessibleBehavior ToWidgetAccessibleBehavior(AccessibleBehavior value) noexcept {
    return static_cast<WidgetAccessibleBehavior>(value);
}

constexpr AccessibleBehavior ToElement(WidgetAccessibleBehavior value) noexcept {
    return static_cast<AccessibleBehavior>(value);
}

} // namespace rocks::ui
