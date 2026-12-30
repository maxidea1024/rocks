#pragma once

#include <Meta/Annotations.h>
#include <UiFramework/Effects/ShadowBox.h>

namespace rocks::ui {

// Element 층 ShadowShape에 대응하는 Widget 속성용 리플렉션 enum이다(Rocks 고유 —
// Docs/Design/UiToolkit 45.6절). 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절 — 21.5a절
// Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetShadowShape : uint8 {
    Box = 0,
    Content = 1,
};

static_assert(static_cast<uint8>(WidgetShadowShape::Box) == static_cast<uint8>(ShadowShape::Box),
              "WidgetShadowShape::Box must match ShadowShape::Box");
static_assert(static_cast<uint8>(WidgetShadowShape::Content) ==
                  static_cast<uint8>(ShadowShape::Content),
              "WidgetShadowShape::Content must match ShadowShape::Content");

// Element 층 값과 바꾼다.
constexpr WidgetShadowShape ToWidgetShadowShape(ShadowShape value) noexcept {
    return static_cast<WidgetShadowShape>(value);
}

constexpr ShadowShape ToElement(WidgetShadowShape value) noexcept {
    return static_cast<ShadowShape>(value);
}

} // namespace rocks::ui
