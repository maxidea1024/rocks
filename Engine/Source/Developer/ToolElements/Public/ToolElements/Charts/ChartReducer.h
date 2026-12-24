#pragma once

#include <Core/Containers/Span.h>
#include <ToolElements/Charts/ChartAxis.h>
#include <ToolElements/Charts/ChartBar.h>
#include <ToolElements/Charts/ChartPoint.h>
#include <ToolElements/Charts/ChartPolyline.h>

// 많은 표본을 화소 단위로 줄인다(Docs/Design/UiToolkit 30.3절 — UE FGraphTrackBuilder,
// GraphTrackBuilder.cpp 89–376행). 입력은 x 오름차순(ChartSeries가 검사)이고 보이는 범위는 이진
// 탐색으로 고른다. 화소 x는 정수, y는 반올림이다(y는 아래로 — 값이 클수록 위).
namespace rocks::ui {

// 화면 밖 끝점을 자르는 여유(px)다(float 폭주 방지 — 기울기 유지).
inline constexpr float ChartOffscreenMargin = 16.0f;
// 점 격자(px)와 점 표시 크기다(UE GraphTrack.h 63–67 — PointSizeX·Y 3, PointVisualSize 5.5).
inline constexpr float ChartPointGrid = 3.0f;
inline constexpr float ChartPointVisualSize = 5.5f;

// 값을 차트 화소 y(아래로)로 바꾼다(반올림).
ROCKS_TOOLELEMENTS_API float ChartPixelY(const ChartAxis& y, double value) noexcept;

// 꺾은선: 화소 열마다 처음 → 최대 → 최소 → 마지막, 같은 점은 버림, 왼쪽 밖은 마지막 값만 기억,
// 오른쪽 밖은 첫 점 하나 뒤 멈춤, y NaN은 묶음 끊김. 출력 점 수는 묶음마다 4W + 2 이하다. out은
// 비우고 채운다. 메모리가 모자라면 OutOfMemory다.
ROCKS_TOOLELEMENTS_API Result<void> ReduceLine(Span<const ChartPoint> points, const ChartAxis& x,
                                               const ChartAxis& y, ChartPolyline& out) noexcept;
// 줄이지 않는 꺾은선: 보이는 표본을 모두 반올림 없이 내보낸다. 안티에일리어싱으로 그리는 계산
// 곡선처럼 표본이 화소 수와 비슷한 선에 쓴다. 정수 화소로 옮기면 매끈한 곡선이 꺾여 보인다. 화면
// 밖 끝과 y NaN은 ReduceLine과 같다. 출력 점 수는 보이는 표본 수의 두 배 이하다. 메모리가 모자라면
// OutOfMemory다.
//
// 사용 예:
//   auto placed = series.antialias ? PlaceLine(points, x, y, line) : ReduceLine(points, x, y,
//   line);
ROCKS_TOOLELEMENTS_API Result<void> PlaceLine(Span<const ChartPoint> points, const ChartAxis& x,
                                              const ChartAxis& y, ChartPolyline& out) noexcept;
// 계단: 표본 사이를 가로로 이은 뒤 꺾은선처럼 줄인다.
ROCKS_TOOLELEMENTS_API Result<void> ReduceSteps(Span<const ChartPoint> points, const ChartAxis& x,
                                                const ChartAxis& y, ChartPolyline& out) noexcept;
// 점: 전역 격자(ChartPointGrid)마다 하나다.
ROCKS_TOOLELEMENTS_API Result<void> ReducePoints(Span<const ChartPoint> points, const ChartAxis& x,
                                                 const ChartAxis& y, Array<Vec2>& out) noexcept;
// 막대: 표본 x부터 barWidth(x 단위)까지, 기준선 baseline 값. 폭 1 px 막대는 같은 열·같은 쪽이면
// 합친다(UE AddBox).
ROCKS_TOOLELEMENTS_API Result<void> ReduceBars(Span<const ChartPoint> points, double barWidth,
                                               double baseline, const ChartAxis& x,
                                               const ChartAxis& y, Array<ChartBar>& out) noexcept;
// 영역: 줄인 꺾은선 아래를 기준선 baselineY(px)까지 사다리꼴 삼각형으로 채운다(세 점마다 하나).
ROCKS_TOOLELEMENTS_API Result<void> BuildAreaTriangles(const ChartPolyline& line, float baselineY,
                                                       Array<Vec2>& out) noexcept;

} // namespace rocks::ui
