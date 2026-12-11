#pragma once

#include <Meta/Annotations.h>
#include <TextLayout/TextLayoutModel.h>

namespace rocks::ui {

// Element 층 text::TextWrapPolicy에 대응하는 Widget 속성용 리플렉션 enum이다(UE
// ETextWrappingPolicy). 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget
// 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetTextWrapPolicy : uint8 {
    WordOrCluster = 0,
    Word = 1,
};

static_assert(static_cast<uint8>(WidgetTextWrapPolicy::WordOrCluster) ==
                  static_cast<uint8>(text::TextWrapPolicy::WordOrCluster),
              "WidgetTextWrapPolicy::WordOrCluster must match text::TextWrapPolicy::WordOrCluster");
static_assert(static_cast<uint8>(WidgetTextWrapPolicy::Word) ==
                  static_cast<uint8>(text::TextWrapPolicy::Word),
              "WidgetTextWrapPolicy::Word must match text::TextWrapPolicy::Word");

// Element 층 값과 바꾼다.
constexpr WidgetTextWrapPolicy ToWidgetTextWrapPolicy(text::TextWrapPolicy value) noexcept {
    return static_cast<WidgetTextWrapPolicy>(value);
}

constexpr text::TextWrapPolicy ToElement(WidgetTextWrapPolicy value) noexcept {
    return static_cast<text::TextWrapPolicy>(value);
}

} // namespace rocks::ui
