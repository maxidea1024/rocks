#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Interval.h>
#include <ToolElements/Time/TimeFormat.h>
#include <ToolElements/Time/TimeTick.h>

// 시간 눈금의 간격과 자리다(Docs/Design/UiToolkit 53.12.8절 — UE FFrameRate::ComputeGridSpacing).
//
// 사용 예:
//   const TimeTickStep step = FindTimeTickStep(format, pixels / range.Size(), labelPixels);
//   (void)BuildTimeTicks(range, step, ticks);
namespace rocks::ui {

// 큰 눈금 사이는 글자 너비의 이 배수 이상이다(UE MajorTickMultiplier).
inline constexpr double TimeTickMajorSpread = 2.0;
// 작은 눈금 사이는 글자 너비보다 이만큼 이상 넓다(픽셀, UE MinTickPx).
inline constexpr double TimeTickMinorGap = 5.0;

struct TimeTickStep {
    // 큰 눈금 간격(초)이다. 0이면 눈금이 없다.
    double major = 0;
    // 큰 눈금 하나를 나누는 칸 수다. 1이면 작은 눈금이 없다.
    int32 divisions = 1;
};

// 화면 배율에 맞는 눈금 간격이다. 큰 눈금은 아래 후보 가운데 글자가 들어가는 가장 작은 것이다.
//   - 1초보다 짧으면: 프레임 속도가 있으면 프레임 수의 약수(30 fps — 1·5·15 프레임), 없으면 1·2·5 ×
//     10의 거듭제곱. 프레임보다 잘게 나누지 않는다.
//   - 1초부터: 1·2·5·10·30초, 1·2·5·10·30분, 1·2·5 × 10의 거듭제곱 시간
// 소수 프레임 속도(29.97)를 프레임이나 시각으로 보일 때 1초는 반올림한 프레임 수(30)다. 눈금이 늘
// 프레임 위에 놓이고 글자가 딱 떨어진다.
//
// format이 유효하지 않거나 배율이 양의 유한수가 아니면 눈금이 없다.
ROCKS_TOOLELEMENTS_API TimeTickStep FindTimeTickStep(const TimeFormat& format,
                                                     double pixelsPerSecond,
                                                     double labelPixels) noexcept;

// range를 덮는 눈금을 시간 순서로 out에 채운다. 앞쪽은 range 바로 앞의 큰 눈금부터다(그 글자가 화면
// 안에 걸친다). step에 눈금이 없으면 빈 목록이다. 오류: 할당 실패 OutOfMemory.
ROCKS_TOOLELEMENTS_API Result<void> BuildTimeTicks(const Interval<double>& range,
                                                   const TimeTickStep& step,
                                                   Array<TimeTick>& out) noexcept;

} // namespace rocks::ui
