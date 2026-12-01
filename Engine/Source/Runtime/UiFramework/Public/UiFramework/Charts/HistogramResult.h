#pragma once

#include <Base/Types.h>

namespace rocks::ui {

// 히스토그램 결과다: 칸 폭(막대 시리즈 barWidth로 쓴다)과 세지 않은 값(비유한·범위 밖) 수다.
struct HistogramResult {
    double binWidth = 0;
    usize skipped = 0;
};

} // namespace rocks::ui
