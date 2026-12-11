#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Controls/Button.h>

namespace rocks::ui {

// Element 층 ButtonPressMethod에 대응하는 Widget 속성용 리플렉션 enum이다(UE EButtonPressMethod).
// 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetButtonPressMethod : uint8 {
    DownAndUp = 0,
    Down = 1,
    Up = 2,
};

static_assert(static_cast<uint8>(WidgetButtonPressMethod::DownAndUp) ==
                  static_cast<uint8>(ButtonPressMethod::DownAndUp),
              "WidgetButtonPressMethod::DownAndUp must match ButtonPressMethod::DownAndUp");
static_assert(static_cast<uint8>(WidgetButtonPressMethod::Down) ==
                  static_cast<uint8>(ButtonPressMethod::Down),
              "WidgetButtonPressMethod::Down must match ButtonPressMethod::Down");
static_assert(static_cast<uint8>(WidgetButtonPressMethod::Up) ==
                  static_cast<uint8>(ButtonPressMethod::Up),
              "WidgetButtonPressMethod::Up must match ButtonPressMethod::Up");

// Element 층 값과 바꾼다.
constexpr WidgetButtonPressMethod ToWidgetButtonPressMethod(ButtonPressMethod value) noexcept {
    return static_cast<WidgetButtonPressMethod>(value);
}

constexpr ButtonPressMethod ToElement(WidgetButtonPressMethod value) noexcept {
    return static_cast<ButtonPressMethod>(value);
}

} // namespace rocks::ui
