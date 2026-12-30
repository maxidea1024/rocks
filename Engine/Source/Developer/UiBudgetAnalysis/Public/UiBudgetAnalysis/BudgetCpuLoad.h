#pragma once

#include <Platform/Clock.h>

namespace rocks::ui::budget {

// 측정 중 다른 프로세스 부하(기계 전체 CPU 시간에서 다른 프로세스가 쓴 몫)의 한도다(Docs/Design/
// UiToolkit 50.6절 UB3c). 평균이나 구간 최댓값이 이보다 크면 그 측정은 판정에 쓰지 않는다(다른
// 빌드·시험이 코어를 나눠 쓰면 프레임 시간이 부풀어 예산 판정이 틀린다).
inline constexpr double BudgetOtherCpuLoadLimit = 0.10;

// begin에서 end까지 다른 프로세스 부하(0–1)다: (Δ systemBusy − Δ process) ÷ Δ systemTotal. 두 값은
// 같은 프로세스에서 platform::QueryCpuTimes로 읽은 것이어야 한다(end가 나중). 기계 전체 시간이
// 늘지 않았으면(OS 갱신 단위보다 짧은 구간) 0이고, OS 값의 갱신 시점 차이로 범위를 벗어난 값은
// 0–1로 자른다. 실패하지 않는다.
//
// 사용 예:
//   platform::CpuTimes begin;
//   platform::CpuTimes end;
//   if (platform::QueryCpuTimes(begin) == platform::CpuTimesQuery::Ok) {
//       /* ... 측정 ... */
//       if (platform::QueryCpuTimes(end) == platform::CpuTimesQuery::Ok &&
//           BudgetOtherCpuLoad(begin, end) > BudgetOtherCpuLoadLimit) { /* 측정 버림 */ }
//   }
ROCKS_UIBUDGETANALYSIS_API double BudgetOtherCpuLoad(const platform::CpuTimes& begin,
                                                     const platform::CpuTimes& end) noexcept;

} // namespace rocks::ui::budget
