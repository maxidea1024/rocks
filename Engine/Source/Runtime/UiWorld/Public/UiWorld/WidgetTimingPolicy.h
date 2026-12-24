#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 월드 공간 위젯의 다시 그리기 간격과 애니메이션이 따르는 시계다(UE EWidgetTimingPolicy —
// Docs/Design/UiToolkit 53.11.4절).
//   RealTime — 실제 시간. 게임이 멈추거나 느려져도 흐른다.
//   GameTime — 게임 시간. 일시 정지와 시간 배율을 따른다.
ROCKS_ENUM(ScriptType)
enum class WidgetTimingPolicy : uint8 {
    RealTime = 0,
    GameTime = 1,
};

} // namespace rocks::ui
