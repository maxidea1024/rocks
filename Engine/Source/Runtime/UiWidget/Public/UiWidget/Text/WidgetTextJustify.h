#pragma once

#include <Meta/Annotations.h>
#include <TextLayout/TextLayoutModel.h>

namespace rocks::ui {

// Element 층 text::TextAlignment에 대응하는 Widget 속성용 리플렉션 enum이다(UE ETextJustify). 값
// 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetTextJustify : uint8 {
    Left = 0,
    Center = 1,
    Right = 2,
};

static_assert(static_cast<uint8>(WidgetTextJustify::Left) ==
                  static_cast<uint8>(text::TextAlignment::Left),
              "WidgetTextJustify::Left must match text::TextAlignment::Left");
static_assert(static_cast<uint8>(WidgetTextJustify::Center) ==
                  static_cast<uint8>(text::TextAlignment::Center),
              "WidgetTextJustify::Center must match text::TextAlignment::Center");
static_assert(static_cast<uint8>(WidgetTextJustify::Right) ==
                  static_cast<uint8>(text::TextAlignment::Right),
              "WidgetTextJustify::Right must match text::TextAlignment::Right");

// Element 층 값과 바꾼다.
constexpr WidgetTextJustify ToWidgetTextJustify(text::TextAlignment value) noexcept {
    return static_cast<WidgetTextJustify>(value);
}

constexpr text::TextAlignment ToElement(WidgetTextJustify value) noexcept {
    return static_cast<text::TextAlignment>(value);
}

} // namespace rocks::ui
