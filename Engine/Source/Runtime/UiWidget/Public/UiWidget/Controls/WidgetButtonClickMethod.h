#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

// Element 층 ButtonClickMethod에 대응하는 Widget 속성용 리플렉션 enum이다(UE EButtonClickMethod).
// 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetButtonClickMethod : uint8 {
    DownAndUp = 0,
    Down = 1,
    Up = 2,
    Precise = 3,
};

static_assert(static_cast<uint8>(WidgetButtonClickMethod::DownAndUp) ==
                  static_cast<uint8>(ButtonClickMethod::DownAndUp),
              "WidgetButtonClickMethod::DownAndUp must match ButtonClickMethod::DownAndUp");
static_assert(static_cast<uint8>(WidgetButtonClickMethod::Down) ==
                  static_cast<uint8>(ButtonClickMethod::Down),
              "WidgetButtonClickMethod::Down must match ButtonClickMethod::Down");
static_assert(static_cast<uint8>(WidgetButtonClickMethod::Up) ==
                  static_cast<uint8>(ButtonClickMethod::Up),
              "WidgetButtonClickMethod::Up must match ButtonClickMethod::Up");
static_assert(static_cast<uint8>(WidgetButtonClickMethod::Precise) ==
                  static_cast<uint8>(ButtonClickMethod::Precise),
              "WidgetButtonClickMethod::Precise must match ButtonClickMethod::Precise");

// Element 층 값과 바꾼다.
constexpr WidgetButtonClickMethod ToWidgetButtonClickMethod(ButtonClickMethod value) noexcept {
    return static_cast<WidgetButtonClickMethod>(value);
}

constexpr ButtonClickMethod ToElement(WidgetButtonClickMethod value) noexcept {
    return static_cast<ButtonClickMethod>(value);
}

} // namespace rocks::ui
