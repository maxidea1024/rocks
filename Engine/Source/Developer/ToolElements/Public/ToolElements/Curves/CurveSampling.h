#pragma once

#include <ToolElements/Curves/CurveSource.h>
#include <ToolElements/Curves/CurveSpace.h>

namespace rocks::ui {

// 곡선 하나를 그릴 때의 점 상한이다. 닿으면 더 나누지 않는다.
inline constexpr usize MaxCurveSamplePoints = 32768;

// 화면에 보이는 곡선을 꺾은선 점(픽셀)으로 만든다(Docs/Design/UiToolkit 53.12.3절 — UE
// RefineCurvePoints). 보이는 키와 화면 양 끝에서 시작해, 구간 안의 값이 직선에서 1 px 넘게 벗어나면
// 더 나눈다. 계단 구간은 다음 키 시간에 수직선을 넣는다. 같은 픽셀 열에 키가 몰리면 열마다 처음·
// 최소·최대·마지막만 남기므로 점 수는 화면 너비에 비례한다.
//
// keys는 source.ReadKeys의 결과(시간 순서)다. out은 비우고 채운다. 넓이가 없는 space면 빈 목록이다.
//
// 사용 예:
//   Array<CurveKeyView> keys(allocator);
//   Array<Vec2> points(allocator);
//   if (source.ReadKeys(keys) && SampleCurve(source, keys.View(), space, points)) {
//       (void)list.TryAddLines(geometry, points.View(), style, layer);
//   }
ROCKS_TOOLELEMENTS_API Result<void> SampleCurve(const CurveSource& source,
                                                Span<const CurveKeyView> keys,
                                                const CurveSpace& space, Array<Vec2>& out) noexcept;

} // namespace rocks::ui
