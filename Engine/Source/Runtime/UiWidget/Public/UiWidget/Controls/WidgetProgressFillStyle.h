#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Controls/ProgressBar.h>

namespace rocks::ui {

// Element 층 ProgressFillStyle에 대응하는 Widget 속성용 리플렉션 enum이다(UE
// EProgressBarFillStyle). 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget
// 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetProgressFillStyle : uint8 {
    Scale = 0,
    Mask = 1,
};

static_assert(static_cast<uint8>(WidgetProgressFillStyle::Scale) ==
                  static_cast<uint8>(ProgressFillStyle::Scale),
              "WidgetProgressFillStyle::Scale must match ProgressFillStyle::Scale");
static_assert(static_cast<uint8>(WidgetProgressFillStyle::Mask) ==
                  static_cast<uint8>(ProgressFillStyle::Mask),
              "WidgetProgressFillStyle::Mask must match ProgressFillStyle::Mask");

// Element 층 값과 바꾼다.
constexpr WidgetProgressFillStyle ToWidgetProgressFillStyle(ProgressFillStyle value) noexcept {
    return static_cast<WidgetProgressFillStyle>(value);
}

constexpr ProgressFillStyle ToElement(WidgetProgressFillStyle value) noexcept {
    return static_cast<ProgressFillStyle>(value);
}

} // namespace rocks::ui
