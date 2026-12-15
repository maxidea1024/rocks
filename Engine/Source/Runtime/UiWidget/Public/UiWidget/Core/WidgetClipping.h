#pragma once

#include <Meta/Annotations.h>
#include <UiCore/Element.h>

namespace rocks::ui {

// Widget의 자르기 방식이다(UE EWidgetClipping). Element 층 ElementClipping과 값 번호가 같다
// (Docs/Design/UiToolkit 46.2절, 48.2.1절).
//   Inherit                         — 자기 경계로 자르지 않고 부모 자르기만 따른다.
//   ClipToBounds                    — 자기와 자식의 그리기·입력을 자기 경계 안으로 제한한다.
//   ClipToBoundsWithoutIntersecting — 부모 자르기와 교차하지 않고 새로 자른다(가장 가까운
//                                     ClipToBoundsAlways 조상과는 교차한다).
//   ClipToBoundsAlways              — ClipToBounds처럼 자르고, 교차 없는 자손도 이 경계를 넘지
//                                     못한다.
//   OnDemand                        — 원하는 크기가 할당보다 1 넘게 크면 ClipToBounds, 아니면
//                                     Inherit다.
ROCKS_ENUM(ScriptType)
enum class WidgetClipping : uint8 {
    Inherit = 0,
    ClipToBounds = 1,
    ClipToBoundsWithoutIntersecting = 2,
    ClipToBoundsAlways = 3,
    OnDemand = 4,
};

static_assert(static_cast<uint8>(WidgetClipping::Inherit) ==
                  static_cast<uint8>(ElementClipping::Inherit),
              "WidgetClipping::Inherit must match ElementClipping::Inherit");
static_assert(static_cast<uint8>(WidgetClipping::ClipToBounds) ==
                  static_cast<uint8>(ElementClipping::ClipToBounds),
              "WidgetClipping::ClipToBounds must match ElementClipping::ClipToBounds");
static_assert(static_cast<uint8>(WidgetClipping::ClipToBoundsWithoutIntersecting) ==
                  static_cast<uint8>(ElementClipping::ClipToBoundsWithoutIntersecting),
              "WidgetClipping::ClipToBoundsWithoutIntersecting must match "
              "ElementClipping::ClipToBoundsWithoutIntersecting");
static_assert(static_cast<uint8>(WidgetClipping::ClipToBoundsAlways) ==
                  static_cast<uint8>(ElementClipping::ClipToBoundsAlways),
              "WidgetClipping::ClipToBoundsAlways must match ElementClipping::ClipToBoundsAlways");
static_assert(static_cast<uint8>(WidgetClipping::OnDemand) ==
                  static_cast<uint8>(ElementClipping::OnDemand),
              "WidgetClipping::OnDemand must match ElementClipping::OnDemand");

// Element 층 값과 바꾼다.
constexpr WidgetClipping ToWidgetClipping(ElementClipping value) noexcept {
    return static_cast<WidgetClipping>(value);
}

constexpr ElementClipping ToElement(WidgetClipping value) noexcept {
    return static_cast<ElementClipping>(value);
}

} // namespace rocks::ui
