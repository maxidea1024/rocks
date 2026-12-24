#pragma once

#include <UiCore/PaintList.h>

namespace rocks::ui {

// 1 px 칠·빔 무늬 점선을 [left, right) 구간에 그린다(UE "Old/HyperlinkDotted" — Docs/Design/
// UiToolkit 22.12절 조합 밑줄, 27.7절 링크 보통 밑줄). y는 선 위 끝, 좌표는 area 로컬이다. 무늬
// 위상은 phaseOrigin 기준이라 클러스터·구간 경계에서 끊기지 않는다. 기록 실패는 그 오류다.
ROCKS_UIFRAMEWORK_API Result<void> PaintDottedLine(PaintList& list, const Geometry& area,
                                                   float left, float right, float y,
                                                   float thickness, float phaseOrigin,
                                                   LinearColor color, int32 layer) noexcept;

} // namespace rocks::ui
