#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 차트 축 종류다(Docs/Design/UiToolkit 30.3절). 종류마다 배율 한도·이동 한도·눈금 규칙이 다르다.
enum class ChartAxisKind : uint8 {
    // 값 축(UE FAxisViewportDouble — 좋은 수 눈금, 배율 1e-12..1e12).
    Value,
    // 시간 축(초 — UE FTimingTrackViewport, 눈금자 규칙).
    Time
};

} // namespace rocks::ui
