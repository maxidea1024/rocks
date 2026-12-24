#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Interval.h>
#include <ToolElements/Curves/CurveGridLine.h>

namespace rocks::ui {

// 큰 격자 선 사이를 나누는 칸 수다(UE).
inline constexpr int32 CurveGridMinorDivisions = 4;

// range를 pixels 길이로 보일 때의 격자 선을 값 순서로 out에 채운다(Docs/Design/UiToolkit 53.12.4절
// — UE ConstructYGridLines). 큰 선은 spacing 픽셀에 가까운 2·5의 거듭제곱 × 10의 거듭제곱
// 간격이고, 그 사이를 CurveGridMinorDivisions로 나눈다. range 밖의 선은 넣지 않는다. 큰 선의
// 간격(값 단위)을 돌려준다.
//
// pixels나 spacing이 0 이하면 빈 목록과 0이다. 할당 실패는 OutOfMemory다.
//
// 사용 예:
//   auto step = BuildCurveGridLines(space.Value(), space.Size().y, space.Size().y / 5, lines);
ROCKS_TOOLELEMENTS_API Result<double> BuildCurveGridLines(const Interval<double>& range,
                                                          double pixels, double spacing,
                                                          Array<CurveGridLine>& out) noexcept;

} // namespace rocks::ui
