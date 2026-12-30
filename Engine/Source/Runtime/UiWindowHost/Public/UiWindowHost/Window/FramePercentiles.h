#pragma once

#include <Core/Containers/Span.h>

namespace rocks::ui {

// 표본 하나의 백분위다(Docs/Design/UiToolkit 50.2절 — 예산 측정). 단위는 표본과 같다.
struct FramePercentiles {
    double p50 = 0;
    double p95 = 0;
    double maximum = 0;
};

// values의 p50·p95·최대를 nearest-rank로 낸다(순위 = ceil(p × n), 1부터). values를 오름차순으로
// 정렬한다(제자리 — 호출한 쪽의 배열이 바뀐다). 비었으면 모두 0이다.
//
// 사용 예:
//   double samples[] = {3, 1, 2};
//   const FramePercentiles result = ComputeFramePercentiles(Span<double>(samples, 3));
//   // result.p50 == 2, result.p95 == 3, result.maximum == 3
ROCKS_UIWINDOWHOST_API FramePercentiles ComputeFramePercentiles(Span<double> values) noexcept;

} // namespace rocks::ui
