#pragma once

#include <Meta/Annotations.h>
#include <Input/InputTypes.h>

namespace rocks::ui {

// Element 층 input::MouseCursor에 대응하는 Widget 속성용 리플렉션 enum이다(UE EMouseCursor). 값
// 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetMouseCursor : uint8 {
    Arrow = 0,
    ResizeHorizontal = 1,
    ResizeVertical = 2,
    Text = 3,
    Hand = 4,
    Crosshair = 5,
    Move = 6,
    ResizeNorthWestSouthEast = 7,
    ResizeNorthEastSouthWest = 8,
    Unavailable = 9,
    Wait = 10,
    EyeDropper = 11,
};

static_assert(static_cast<uint8>(WidgetMouseCursor::Arrow) ==
                  static_cast<uint8>(input::MouseCursor::Arrow),
              "WidgetMouseCursor::Arrow must match input::MouseCursor::Arrow");
static_assert(
    static_cast<uint8>(WidgetMouseCursor::ResizeHorizontal) ==
        static_cast<uint8>(input::MouseCursor::ResizeHorizontal),
    "WidgetMouseCursor::ResizeHorizontal must match input::MouseCursor::ResizeHorizontal");
static_assert(static_cast<uint8>(WidgetMouseCursor::ResizeVertical) ==
                  static_cast<uint8>(input::MouseCursor::ResizeVertical),
              "WidgetMouseCursor::ResizeVertical must match input::MouseCursor::ResizeVertical");
static_assert(static_cast<uint8>(WidgetMouseCursor::Text) ==
                  static_cast<uint8>(input::MouseCursor::Text),
              "WidgetMouseCursor::Text must match input::MouseCursor::Text");
static_assert(static_cast<uint8>(WidgetMouseCursor::Hand) ==
                  static_cast<uint8>(input::MouseCursor::Hand),
              "WidgetMouseCursor::Hand must match input::MouseCursor::Hand");
static_assert(static_cast<uint8>(WidgetMouseCursor::Crosshair) ==
                  static_cast<uint8>(input::MouseCursor::Crosshair),
              "WidgetMouseCursor::Crosshair must match input::MouseCursor::Crosshair");
static_assert(static_cast<uint8>(WidgetMouseCursor::Move) ==
                  static_cast<uint8>(input::MouseCursor::Move),
              "WidgetMouseCursor::Move must match input::MouseCursor::Move");
static_assert(static_cast<uint8>(WidgetMouseCursor::ResizeNorthWestSouthEast) ==
                  static_cast<uint8>(input::MouseCursor::ResizeNorthWestSouthEast),
              "WidgetMouseCursor::ResizeNorthWestSouthEast must match "
              "input::MouseCursor::ResizeNorthWestSouthEast");
static_assert(static_cast<uint8>(WidgetMouseCursor::ResizeNorthEastSouthWest) ==
                  static_cast<uint8>(input::MouseCursor::ResizeNorthEastSouthWest),
              "WidgetMouseCursor::ResizeNorthEastSouthWest must match "
              "input::MouseCursor::ResizeNorthEastSouthWest");
static_assert(static_cast<uint8>(WidgetMouseCursor::Unavailable) ==
                  static_cast<uint8>(input::MouseCursor::Unavailable),
              "WidgetMouseCursor::Unavailable must match input::MouseCursor::Unavailable");
static_assert(static_cast<uint8>(WidgetMouseCursor::Wait) ==
                  static_cast<uint8>(input::MouseCursor::Wait),
              "WidgetMouseCursor::Wait must match input::MouseCursor::Wait");
static_assert(static_cast<uint8>(WidgetMouseCursor::EyeDropper) ==
                  static_cast<uint8>(input::MouseCursor::EyeDropper),
              "WidgetMouseCursor::EyeDropper must match input::MouseCursor::EyeDropper");
static_assert(input::LastMouseCursor == input::MouseCursor::EyeDropper,
              "input::MouseCursor gained values; update WidgetMouseCursor");

// Element 층 값과 바꾼다.
constexpr WidgetMouseCursor ToWidgetMouseCursor(input::MouseCursor value) noexcept {
    return static_cast<WidgetMouseCursor>(value);
}

constexpr input::MouseCursor ToElement(WidgetMouseCursor value) noexcept {
    return static_cast<input::MouseCursor>(value);
}

} // namespace rocks::ui
