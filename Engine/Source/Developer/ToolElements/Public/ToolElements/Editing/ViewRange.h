#pragma once

#include <Core/Math/Interval.h>

// 확대하고 옮기는 화면의 한 축이다(Docs/Design/UiToolkit 53.12.3절). 곡선 화면의 두 축과 시간
// 눈금이 같은 한도와 같은 계산을 쓴다.
namespace rocks::ui {

// 보이는 범위의 끝이 넘지 않는 크기다(UE ClampRange).
inline constexpr double ViewRangeLimit = 1.0e9;
// 보이는 범위의 가장 짧은 길이다. 더 확대하면 좌표를 구별하지 못한다.
inline constexpr double ViewRangeMinimumSpan = 1.0e-6;

// 한도 안으로 자르고 너무 짧으면 가운데를 지켜 늘린다. view는 유한하고 min ≤ max다.
ROCKS_TOOLELEMENTS_API Interval<double> ClampViewRange(const Interval<double>& view) noexcept;
// at의 자리를 지키고 길이에 factor를 곱한다(1보다 작으면 확대). 비유한이거나 0 이하인 factor는
// 무시한다.
ROCKS_TOOLELEMENTS_API Interval<double> ZoomViewRange(const Interval<double>& view, double at,
                                                      double factor) noexcept;
// offset만큼 옮긴다. 한도에 닿으면 길이를 지키려고 움직이지 않는다. 비유한 값은 무시한다.
ROCKS_TOOLELEMENTS_API Interval<double> PanViewRange(const Interval<double>& view,
                                                     double offset) noexcept;

} // namespace rocks::ui
