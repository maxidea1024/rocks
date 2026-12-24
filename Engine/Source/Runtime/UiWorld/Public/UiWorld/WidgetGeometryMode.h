#pragma once

#include <Meta/Annotations.h>

namespace rocks::ui {

// 월드 공간 위젯이 놓이는 면이다(UE EWidgetGeometryMode — Docs/Design/UiToolkit 53.11.3절).
//   Plane    — 평면.
//   Cylinder — 앞에서 볼 때 오목하게 휜 원통 조각. 그리기 너비가 호의 길이다.
ROCKS_ENUM(ScriptType)
enum class WidgetGeometryMode : uint8 {
    Plane = 0,
    Cylinder = 1,
};

} // namespace rocks::ui
