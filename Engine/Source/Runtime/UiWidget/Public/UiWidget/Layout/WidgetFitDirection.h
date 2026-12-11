#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Layout/FitBox.h>

namespace rocks::ui {

// Element 층 FitDirection에 대응하는 Widget 속성용 리플렉션 enum이다(UE EStretchDirection). 값
// 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetFitDirection : uint8 {
    Both = 0,
    ShrinkOnly = 1,
    GrowOnly = 2,
};

static_assert(static_cast<uint8>(WidgetFitDirection::Both) ==
                  static_cast<uint8>(FitDirection::Both),
              "WidgetFitDirection::Both must match FitDirection::Both");
static_assert(static_cast<uint8>(WidgetFitDirection::ShrinkOnly) ==
                  static_cast<uint8>(FitDirection::ShrinkOnly),
              "WidgetFitDirection::ShrinkOnly must match FitDirection::ShrinkOnly");
static_assert(static_cast<uint8>(WidgetFitDirection::GrowOnly) ==
                  static_cast<uint8>(FitDirection::GrowOnly),
              "WidgetFitDirection::GrowOnly must match FitDirection::GrowOnly");

// Element 층 값과 바꾼다.
constexpr WidgetFitDirection ToWidgetFitDirection(FitDirection value) noexcept {
    return static_cast<WidgetFitDirection>(value);
}

constexpr FitDirection ToElement(WidgetFitDirection value) noexcept {
    return static_cast<FitDirection>(value);
}

} // namespace rocks::ui
