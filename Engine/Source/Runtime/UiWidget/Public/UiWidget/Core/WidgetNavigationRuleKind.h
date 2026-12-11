#pragma once

#include <Meta/Annotations.h>
#include <UiCore/NavigationRule.h>

namespace rocks::ui {

// Element 층 NavigationRule에 대응하는 Widget 속성용 리플렉션 enum이다(UE EUINavigationRule). 값
// 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetNavigationRuleKind : uint8 {
    Escape = 0,
    Stop = 1,
    Wrap = 2,
    Explicit = 3,
    Custom = 4,
    CustomBoundary = 5,
};

static_assert(static_cast<uint8>(WidgetNavigationRuleKind::Escape) ==
                  static_cast<uint8>(NavigationRule::Escape),
              "WidgetNavigationRuleKind::Escape must match NavigationRule::Escape");
static_assert(static_cast<uint8>(WidgetNavigationRuleKind::Stop) ==
                  static_cast<uint8>(NavigationRule::Stop),
              "WidgetNavigationRuleKind::Stop must match NavigationRule::Stop");
static_assert(static_cast<uint8>(WidgetNavigationRuleKind::Wrap) ==
                  static_cast<uint8>(NavigationRule::Wrap),
              "WidgetNavigationRuleKind::Wrap must match NavigationRule::Wrap");
static_assert(static_cast<uint8>(WidgetNavigationRuleKind::Explicit) ==
                  static_cast<uint8>(NavigationRule::Explicit),
              "WidgetNavigationRuleKind::Explicit must match NavigationRule::Explicit");
static_assert(static_cast<uint8>(WidgetNavigationRuleKind::Custom) ==
                  static_cast<uint8>(NavigationRule::Custom),
              "WidgetNavigationRuleKind::Custom must match NavigationRule::Custom");
static_assert(static_cast<uint8>(WidgetNavigationRuleKind::CustomBoundary) ==
                  static_cast<uint8>(NavigationRule::CustomBoundary),
              "WidgetNavigationRuleKind::CustomBoundary must match NavigationRule::CustomBoundary");

// Element 층 값과 바꾼다.
constexpr WidgetNavigationRuleKind ToWidgetNavigationRuleKind(NavigationRule value) noexcept {
    return static_cast<WidgetNavigationRuleKind>(value);
}

constexpr NavigationRule ToElement(WidgetNavigationRuleKind value) noexcept {
    return static_cast<NavigationRule>(value);
}

} // namespace rocks::ui
