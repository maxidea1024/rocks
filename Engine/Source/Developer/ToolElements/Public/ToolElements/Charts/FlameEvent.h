#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// flame chart 구간 하나다(Docs/Design/UiToolkit 30.4절 — UE 타이밍 이벤트). 시각은 초(double), 색은
// ARGB(UE EventColor와 같은 배치), 이름은 FlameChart 이름 표의 번호다. 깊이마다 시작 오름차순이다.
struct FlameEvent {
    double start = 0;
    double end = 0;
    uint32 color = 0xFF808080u;
    uint32 nameIndex = 0;
};

} // namespace rocks::ui
