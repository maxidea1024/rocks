#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// Widget의 자르기 방식이다(UE EWidgetClipping). Element는 자기 경계로 자를지(bool)만 다루므로 두
// 값만 둔다(Docs/Design/UiToolkit 46.2절 — UE의 ClipToBoundsWithoutIntersecting·ClipToBoundsAlways·
// OnDemand는 Element 기능이 생기면 더한다).
//   Inherit      — 자기 경계로 자르지 않고 부모 자르기만 따른다(UE Inherit와 같다).
//   ClipToBounds — 자기와 자식의 그리기·입력을 자기 경계 안으로 제한한다.
ROCKS_ENUM(ScriptType)
enum class WidgetClipping : uint8 {
    Inherit = 0,
    ClipToBounds = 1,
};

// Element::SetClipToBounds 값으로 바꾼다.
constexpr bool ToElement(WidgetClipping value) noexcept {
    return value == WidgetClipping::ClipToBounds;
}

constexpr WidgetClipping ToWidgetClipping(bool clipToBounds) noexcept {
    return clipToBounds ? WidgetClipping::ClipToBounds : WidgetClipping::Inherit;
}

} // namespace rocks::ui
