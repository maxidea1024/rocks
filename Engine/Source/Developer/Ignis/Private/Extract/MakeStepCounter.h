#pragma once

#include <Progress/ProgressScope.h>

namespace rocks::bake_extract {

// progress의 지금 구간을 채우는 계수다. 진행을 보고하지 않거나 만들 수 없으면 아무 일도 하지 않는
// 계수다. 추출의 결과는 진행 보고와 관계없다.
inline ProgressCounter MakeStepCounter(ProgressScope& progress, uint64 total) noexcept {
    auto made = progress.MakeCounter(total);
    return made ? static_cast<ProgressCounter&&>(made.Value()) : ProgressCounter();
}

} // namespace rocks::bake_extract
