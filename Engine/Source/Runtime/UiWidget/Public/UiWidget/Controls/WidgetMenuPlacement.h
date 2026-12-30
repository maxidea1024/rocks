#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Popups/MenuAnchor.h>

namespace rocks::ui {

// Element 층 MenuPlacement에 대응하는 Widget 속성용 리플렉션 enum이다(UE EMenuPlacement). 값 번호가
// Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetMenuPlacement : uint8 {
    Below = 0,
    CenteredBelow = 1,
    BelowRight = 2,
    ComboBox = 3,
    ComboBoxRight = 4,
    Right = 5,
    Above = 6,
    CenteredAbove = 7,
    AboveRight = 8,
    Left = 9,
    Center = 10,
    RightCenter = 11,
    MatchBottomLeft = 12,
};

static_assert(static_cast<uint8>(WidgetMenuPlacement::Below) ==
                  static_cast<uint8>(MenuPlacement::Below),
              "WidgetMenuPlacement::Below must match MenuPlacement::Below");
static_assert(static_cast<uint8>(WidgetMenuPlacement::CenteredBelow) ==
                  static_cast<uint8>(MenuPlacement::CenteredBelow),
              "WidgetMenuPlacement::CenteredBelow must match MenuPlacement::CenteredBelow");
static_assert(static_cast<uint8>(WidgetMenuPlacement::BelowRight) ==
                  static_cast<uint8>(MenuPlacement::BelowRight),
              "WidgetMenuPlacement::BelowRight must match MenuPlacement::BelowRight");
static_assert(static_cast<uint8>(WidgetMenuPlacement::ComboBox) ==
                  static_cast<uint8>(MenuPlacement::ComboBox),
              "WidgetMenuPlacement::ComboBox must match MenuPlacement::ComboBox");
static_assert(static_cast<uint8>(WidgetMenuPlacement::ComboBoxRight) ==
                  static_cast<uint8>(MenuPlacement::ComboBoxRight),
              "WidgetMenuPlacement::ComboBoxRight must match MenuPlacement::ComboBoxRight");
static_assert(static_cast<uint8>(WidgetMenuPlacement::Right) ==
                  static_cast<uint8>(MenuPlacement::Right),
              "WidgetMenuPlacement::Right must match MenuPlacement::Right");
static_assert(static_cast<uint8>(WidgetMenuPlacement::Above) ==
                  static_cast<uint8>(MenuPlacement::Above),
              "WidgetMenuPlacement::Above must match MenuPlacement::Above");
static_assert(static_cast<uint8>(WidgetMenuPlacement::CenteredAbove) ==
                  static_cast<uint8>(MenuPlacement::CenteredAbove),
              "WidgetMenuPlacement::CenteredAbove must match MenuPlacement::CenteredAbove");
static_assert(static_cast<uint8>(WidgetMenuPlacement::AboveRight) ==
                  static_cast<uint8>(MenuPlacement::AboveRight),
              "WidgetMenuPlacement::AboveRight must match MenuPlacement::AboveRight");
static_assert(static_cast<uint8>(WidgetMenuPlacement::Left) ==
                  static_cast<uint8>(MenuPlacement::Left),
              "WidgetMenuPlacement::Left must match MenuPlacement::Left");
static_assert(static_cast<uint8>(WidgetMenuPlacement::Center) ==
                  static_cast<uint8>(MenuPlacement::Center),
              "WidgetMenuPlacement::Center must match MenuPlacement::Center");
static_assert(static_cast<uint8>(WidgetMenuPlacement::RightCenter) ==
                  static_cast<uint8>(MenuPlacement::RightCenter),
              "WidgetMenuPlacement::RightCenter must match MenuPlacement::RightCenter");
static_assert(static_cast<uint8>(WidgetMenuPlacement::MatchBottomLeft) ==
                  static_cast<uint8>(MenuPlacement::MatchBottomLeft),
              "WidgetMenuPlacement::MatchBottomLeft must match MenuPlacement::MatchBottomLeft");

// Element 층 값과 바꾼다.
constexpr WidgetMenuPlacement ToWidgetMenuPlacement(MenuPlacement value) noexcept {
    return static_cast<WidgetMenuPlacement>(value);
}

constexpr MenuPlacement ToElement(WidgetMenuPlacement value) noexcept {
    return static_cast<MenuPlacement>(value);
}

} // namespace rocks::ui
