#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Controls/ProgressBar.h>

namespace rocks::ui {

// Element 층 ProgressDirection에 대응하는 Widget 속성용 리플렉션 enum이다(UE EProgressBarFillType).
// 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetProgressDirection : uint8 {
    LeftToRight = 0,
    RightToLeft = 1,
    TopToBottom = 2,
    BottomToTop = 3,
    FromCenter = 4,
    FromCenterHorizontal = 5,
    FromCenterVertical = 6,
};

static_assert(static_cast<uint8>(WidgetProgressDirection::LeftToRight) ==
                  static_cast<uint8>(ProgressDirection::LeftToRight),
              "WidgetProgressDirection::LeftToRight must match ProgressDirection::LeftToRight");
static_assert(static_cast<uint8>(WidgetProgressDirection::RightToLeft) ==
                  static_cast<uint8>(ProgressDirection::RightToLeft),
              "WidgetProgressDirection::RightToLeft must match ProgressDirection::RightToLeft");
static_assert(static_cast<uint8>(WidgetProgressDirection::TopToBottom) ==
                  static_cast<uint8>(ProgressDirection::TopToBottom),
              "WidgetProgressDirection::TopToBottom must match ProgressDirection::TopToBottom");
static_assert(static_cast<uint8>(WidgetProgressDirection::BottomToTop) ==
                  static_cast<uint8>(ProgressDirection::BottomToTop),
              "WidgetProgressDirection::BottomToTop must match ProgressDirection::BottomToTop");
static_assert(static_cast<uint8>(WidgetProgressDirection::FromCenter) ==
                  static_cast<uint8>(ProgressDirection::FromCenter),
              "WidgetProgressDirection::FromCenter must match ProgressDirection::FromCenter");
static_assert(static_cast<uint8>(WidgetProgressDirection::FromCenterHorizontal) ==
                  static_cast<uint8>(ProgressDirection::FromCenterHorizontal),
              "WidgetProgressDirection::FromCenterHorizontal must match "
              "ProgressDirection::FromCenterHorizontal");
static_assert(
    static_cast<uint8>(WidgetProgressDirection::FromCenterVertical) ==
        static_cast<uint8>(ProgressDirection::FromCenterVertical),
    "WidgetProgressDirection::FromCenterVertical must match ProgressDirection::FromCenterVertical");

// Element 층 값과 바꾼다.
constexpr WidgetProgressDirection ToWidgetProgressDirection(ProgressDirection value) noexcept {
    return static_cast<WidgetProgressDirection>(value);
}

constexpr ProgressDirection ToElement(WidgetProgressDirection value) noexcept {
    return static_cast<ProgressDirection>(value);
}

} // namespace rocks::ui
