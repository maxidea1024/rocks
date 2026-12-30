#pragma once

namespace rocks::ui {

// 차트 표본 하나다(Docs/Design/UiToolkit 30.3절). x는 유한하고 시리즈 안에서 오름차순(같은 x 허용),
// y가 NaN이면 끊김이다(앞뒤 선을 잇지 않는다).
struct ChartPoint {
    double x = 0;
    double y = 0;
};

} // namespace rocks::ui
