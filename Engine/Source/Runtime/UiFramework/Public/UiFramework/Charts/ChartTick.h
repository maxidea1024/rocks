#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 눈금 하나다(Docs/Design/UiToolkit 30.3절). pixel은 축 기준 px(0 = 보이는 시작)이고 height는 눈금
// 표시 길이다(시간 눈금자 — 큰 11, 짝수 번째 작은 5, 홀수 번째 작은 4 · 값 축은 0 — 격자선).
struct ChartTick {
    double value = 0;
    float pixel = 0;
    float height = 0;
    bool major = false;
};

} // namespace rocks::ui
