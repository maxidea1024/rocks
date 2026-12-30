#pragma once

#include <Meta/Annotations.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// Element 층 Visibility에 대응하는 Widget 속성용 리플렉션 enum이다(UE ESlateVisibility). 값 번호가
// Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetVisibility : uint8 {
    Visible = 0,
    Collapsed = 1,
    Hidden = 2,
    HitTestInvisible = 3,
    SelfHitTestInvisible = 4,
};

static_assert(static_cast<uint8>(WidgetVisibility::Visible) ==
                  static_cast<uint8>(Visibility::Visible),
              "WidgetVisibility::Visible must match Visibility::Visible");
static_assert(static_cast<uint8>(WidgetVisibility::Collapsed) ==
                  static_cast<uint8>(Visibility::Collapsed),
              "WidgetVisibility::Collapsed must match Visibility::Collapsed");
static_assert(static_cast<uint8>(WidgetVisibility::Hidden) ==
                  static_cast<uint8>(Visibility::Hidden),
              "WidgetVisibility::Hidden must match Visibility::Hidden");
static_assert(static_cast<uint8>(WidgetVisibility::HitTestInvisible) ==
                  static_cast<uint8>(Visibility::HitTestInvisible),
              "WidgetVisibility::HitTestInvisible must match Visibility::HitTestInvisible");
static_assert(static_cast<uint8>(WidgetVisibility::SelfHitTestInvisible) ==
                  static_cast<uint8>(Visibility::SelfHitTestInvisible),
              "WidgetVisibility::SelfHitTestInvisible must match Visibility::SelfHitTestInvisible");

// Element 층 값과 바꾼다.
constexpr WidgetVisibility ToWidgetVisibility(Visibility value) noexcept {
    return static_cast<WidgetVisibility>(value);
}

constexpr Visibility ToElement(WidgetVisibility value) noexcept {
    return static_cast<Visibility>(value);
}

} // namespace rocks::ui
