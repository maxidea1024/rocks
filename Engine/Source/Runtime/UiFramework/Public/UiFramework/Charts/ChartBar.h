#pragma once

namespace rocks::ui {

// 줄인 막대 하나다(차트 화소 — UE FGraphSeries::FBox). x·width는 가로, y는 값 쪽 끝이고 다른 끝은
// 기준선이다.
struct ChartBar {
    float x = 0;
    float width = 0;
    float y = 0;
};

} // namespace rocks::ui
