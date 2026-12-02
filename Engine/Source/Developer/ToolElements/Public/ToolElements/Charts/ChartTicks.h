#pragma once

#include <Core/Containers/Array.h>
#include <Core/Text/String.h>
#include <ToolElements/Charts/ChartAxis.h>
#include <ToolElements/Charts/ChartTick.h>

// 축 눈금과 눈금 글자다(Docs/Design/UiToolkit 30.3절).
namespace rocks::ui {

// 시간 눈금자 값이다(UE FTimeRulerTrack::Draw 192–247행).
inline constexpr float ChartTimeMinorSpacing = 5.0f;
inline constexpr float ChartTimeMajorSpacing = 100.0f;
inline constexpr float ChartTimeMinorHeight = 5.0f;
inline constexpr float ChartTimeMajorHeight = 11.0f;
// 시각 글자 정밀도 하한(1 ns)이다.
inline constexpr double ChartTimeMinPrecision = 1.0e-9;
// 값 축 좋은 수 눈금의 최소 간격(px)이다.
inline constexpr float ChartNiceMinSpacing = 40.0f;
// 값 글자의 유효 숫자다.
inline constexpr int32 ChartValueSignificantDigits = 3;

// 시간 축 눈금(UE 눈금자 — 작은 5 px·큰 100 px, 전역 격자에 맞춤)을 out에 쓴다. 큰 눈금은 끝 뒤 한
// 칸까지(글자가 걸치도록) 담는다. 메모리가 모자라면 OutOfMemory다.
ROCKS_TOOLELEMENTS_API Result<void> TimeTicks(const ChartAxis& axis,
                                              Array<ChartTick>& out) noexcept;
// 시각 글자 정밀도(큰 눈금 기간 / 10, 최소 1 ns)다.
ROCKS_TOOLELEMENTS_API double TimeTickPrecision(const ChartAxis& axis) noexcept;
// 값 축 좋은 수(1·2·5 × 10ⁿ) 눈금을 out에 쓴다. 간격은 minSpacing px 이상이다. 간격(값 단위)을
// 돌려준다(0이면 눈금 없음 — 크기·배율이 0).
ROCKS_TOOLELEMENTS_API Result<double> NiceTicks(const ChartAxis& axis, Array<ChartTick>& out,
                                                float minSpacing = ChartNiceMinSpacing) noexcept;

// 초를 단위(s·ms·µs·ns)와 정밀도에 맞춰 out 끝에 쓴다(UE FormatTime 대응 — 예 "12.5 ms"). 고정
// 소수로 쓸 수 없을 만큼 크면 지수 표기다. 값·정밀도가 유한하지 않거나 정밀도 ≤ 0이면
// InvalidArgument, 메모리가 모자라면 OutOfMemory다.
ROCKS_TOOLELEMENTS_API Result<void> FormatChartTime(double seconds, double precision,
                                                    String& out) noexcept;
// 값을 유효 숫자 3자리로 out 끝에 쓴다(siPrefix면 k·M·G 접두어 — 예 "1.25 M"). step이 0보다 크면
// 그 간격을 보일 만큼 소수 자리를 늘린다. |값| ≥ 1e15이거나 0이 아니면서 < 1e-6이면 지수 표기
// ("1.23e+15")다. 값이 유한하지 않으면 InvalidArgument다.
ROCKS_TOOLELEMENTS_API Result<void> FormatChartValue(double value, double step, bool siPrefix,
                                                     String& out) noexcept;

} // namespace rocks::ui
