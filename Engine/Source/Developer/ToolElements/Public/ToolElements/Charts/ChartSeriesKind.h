#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 시리즈 모양이다(Docs/Design/UiToolkit 30.3절).
enum class ChartSeriesKind : uint8 {
    Line,
    // 꺾은선 아래를 기준선까지 채운다.
    Area,
    // 표본마다 막대(x부터 막대 폭)다 — 히스토그램도 이것이다.
    Bars,
    Points,
    // 계단(표본 사이는 가로, 표본에서 세로)이다.
    Steps
};

} // namespace rocks::ui
