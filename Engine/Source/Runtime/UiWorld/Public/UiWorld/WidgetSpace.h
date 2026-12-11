#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 월드 위젯을 그리는 공간이다(UE EWidgetSpace — Docs/Design/UiToolkit 46.2절).
//   World  — 월드의 평면에 그린다(깊이 가림·광선 hit).
//   Screen — 지정 플레이어 화면 위에 투사해 그린다(항상 앞).
ROCKS_ENUM(ScriptType)
enum class WidgetSpace : uint8 {
    World = 0,
    Screen = 1,
};

} // namespace rocks::ui
