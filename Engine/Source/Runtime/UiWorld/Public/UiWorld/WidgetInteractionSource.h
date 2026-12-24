#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 월드 위젯을 가리키는 광선이 나오는 곳이다(UE EWidgetInteractionSource — Docs/Design/UiToolkit
// 53.11.5절).
//   World        — 컴포넌트 위치에서 +X(VR 컨트롤러·손).
//   Mouse        — 소유 플레이어 화면의 마우스 자리.
//   CenterScreen — 소유 플레이어 화면의 가운데(1인칭 조준점).
//   Custom       — SetCustomHitResult로 준 값.
ROCKS_ENUM(ScriptType)
enum class WidgetInteractionSource : uint8 {
    World = 0,
    Mouse = 1,
    CenterScreen = 2,
    Custom = 3,
};

} // namespace rocks::ui
