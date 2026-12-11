#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Layout/FitBox.h>

namespace rocks::ui {

// Element 층 FitMode에 대응하는 Widget 속성용 리플렉션 enum이다(UE EStretch). 값 번호가
// Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetFitMode : uint8 {
    None = 0,
    Fill = 1,
    Fit = 2,
    FitWidth = 3,
    FitHeight = 4,
    Cover = 5,
    User = 6,
};

static_assert(static_cast<uint8>(WidgetFitMode::None) == static_cast<uint8>(FitMode::None),
              "WidgetFitMode::None must match FitMode::None");
static_assert(static_cast<uint8>(WidgetFitMode::Fill) == static_cast<uint8>(FitMode::Fill),
              "WidgetFitMode::Fill must match FitMode::Fill");
static_assert(static_cast<uint8>(WidgetFitMode::Fit) == static_cast<uint8>(FitMode::Fit),
              "WidgetFitMode::Fit must match FitMode::Fit");
static_assert(static_cast<uint8>(WidgetFitMode::FitWidth) == static_cast<uint8>(FitMode::FitWidth),
              "WidgetFitMode::FitWidth must match FitMode::FitWidth");
static_assert(static_cast<uint8>(WidgetFitMode::FitHeight) ==
                  static_cast<uint8>(FitMode::FitHeight),
              "WidgetFitMode::FitHeight must match FitMode::FitHeight");
static_assert(static_cast<uint8>(WidgetFitMode::Cover) == static_cast<uint8>(FitMode::Cover),
              "WidgetFitMode::Cover must match FitMode::Cover");
static_assert(static_cast<uint8>(WidgetFitMode::User) == static_cast<uint8>(FitMode::User),
              "WidgetFitMode::User must match FitMode::User");

// Element 층 값과 바꾼다.
constexpr WidgetFitMode ToWidgetFitMode(FitMode value) noexcept {
    return static_cast<WidgetFitMode>(value);
}

constexpr FitMode ToElement(WidgetFitMode value) noexcept {
    return static_cast<FitMode>(value);
}

} // namespace rocks::ui
