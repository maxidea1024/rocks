#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Scrolling/ScrollView.h>

namespace rocks::ui {

// Element 층 ConsumeMouseWheel에 대응하는 Widget 속성용 리플렉션 enum이다(UE EConsumeMouseWheel).
// 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetConsumeMouseWheel : uint8 {
    WhenScrolling = 0,
    Always = 1,
    Never = 2,
};

static_assert(static_cast<uint8>(WidgetConsumeMouseWheel::WhenScrolling) ==
                  static_cast<uint8>(ConsumeMouseWheel::WhenScrolling),
              "WidgetConsumeMouseWheel::WhenScrolling must match ConsumeMouseWheel::WhenScrolling");
static_assert(static_cast<uint8>(WidgetConsumeMouseWheel::Always) ==
                  static_cast<uint8>(ConsumeMouseWheel::Always),
              "WidgetConsumeMouseWheel::Always must match ConsumeMouseWheel::Always");
static_assert(static_cast<uint8>(WidgetConsumeMouseWheel::Never) ==
                  static_cast<uint8>(ConsumeMouseWheel::Never),
              "WidgetConsumeMouseWheel::Never must match ConsumeMouseWheel::Never");

// Element 층 값과 바꾼다.
constexpr WidgetConsumeMouseWheel ToWidgetConsumeMouseWheel(ConsumeMouseWheel value) noexcept {
    return static_cast<WidgetConsumeMouseWheel>(value);
}

constexpr ConsumeMouseWheel ToElement(WidgetConsumeMouseWheel value) noexcept {
    return static_cast<ConsumeMouseWheel>(value);
}

} // namespace rocks::ui
