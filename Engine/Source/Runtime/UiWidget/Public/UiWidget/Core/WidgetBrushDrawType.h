#pragma once

#include <Base/Types.h>
#include <Meta/Annotations.h>

namespace rocks::ui {

// 저장하는 brush의 그리기 방식이다(UE ESlateBrushDrawType — 값 번호도 UE와 같다). Element 층
// BrushMode와 번호가 달라 WidgetBrush 변환이 바꾼다(Docs/Design/UiToolkit 51.5절 "Widget 스타일
// 저장").
ROCKS_ENUM(ScriptType)
enum class WidgetBrushDrawType : uint8 {
    // 그리지 않는다.
    NoDrawType = 0,
    // 9분할 상자다(margin 비율로 가장자리를 늘이지 않는다).
    Box = 1,
    // 가운데를 비운 9분할 테두리다.
    Border = 2,
    // 이미지 하나를 늘여 그린다. resource가 없으면 tint 단색이다.
    Image = 3,
    // 둥근 상자다(채움 + 안쪽 외곽선 — UE FSlateRoundedBoxBrush).
    RoundedBox = 4,
};

} // namespace rocks::ui
