#pragma once

#include <Meta/Annotations.h>
#include <UiCore/StackLayout.h>

namespace rocks::ui {

// Element 층 StackAlignment에 대응하는 Widget 속성용 리플렉션 enum이다(쌓는 방향의 주축·교차축 정렬
// — UE UStackBoxSlot은 가로·세로 정렬 둘). 값 번호가 Element 층과 같다(Docs/Design/UiToolkit 46.2절
// — 21.5a절 Widget 층 형식).
ROCKS_ENUM(ScriptType)
enum class WidgetAlignment : uint8 {
    Fill = 0,
    Start = 1,
    Center = 2,
    End = 3,
};

static_assert(static_cast<uint8>(WidgetAlignment::Fill) == static_cast<uint8>(StackAlignment::Fill),
              "WidgetAlignment::Fill must match StackAlignment::Fill");
static_assert(static_cast<uint8>(WidgetAlignment::Start) ==
                  static_cast<uint8>(StackAlignment::Start),
              "WidgetAlignment::Start must match StackAlignment::Start");
static_assert(static_cast<uint8>(WidgetAlignment::Center) ==
                  static_cast<uint8>(StackAlignment::Center),
              "WidgetAlignment::Center must match StackAlignment::Center");
static_assert(static_cast<uint8>(WidgetAlignment::End) == static_cast<uint8>(StackAlignment::End),
              "WidgetAlignment::End must match StackAlignment::End");

// Element 층 값과 바꾼다.
constexpr WidgetAlignment ToWidgetAlignment(StackAlignment value) noexcept {
    return static_cast<WidgetAlignment>(value);
}

constexpr StackAlignment ToElement(WidgetAlignment value) noexcept {
    return static_cast<StackAlignment>(value);
}

} // namespace rocks::ui
