#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 연결선 곡선 계산이다(Docs/Design/NodeGraph 11.4절 GD-V8·NG5b WirePainter — UE
// UGraphEditorSettings::ComputeSplineTangent·FConnectionDrawingPolicy). 좌표는 패널 단위다(접선이
// 패널 거리로 정해지므로 곡선 모양은 확대에 따라 달라진다 — UE도 창 좌표로 계산한다).

// 앞으로(끝 x ≥ 시작 x) 가는 선의 가로·세로 차 상한과 접선 배율이다(UE 기본값).
inline constexpr float GraphWireForwardDeltaRange = 1000.0f;
inline constexpr Vec2 GraphWireForwardTangentFromHorizontal{1.0f, 0.0f};
inline constexpr Vec2 GraphWireForwardTangentFromVertical{1.0f, 0.0f};
// 뒤로 가는 선의 상한과 배율이다.
inline constexpr float GraphWireBackwardDeltaRange = 200.0f;
inline constexpr Vec2 GraphWireBackwardTangentFromHorizontal{2.0f, 0.0f};
inline constexpr Vec2 GraphWireBackwardTangentFromVertical{1.5f, 0.0f};
// 곡선을 나눌 때 선분과 곡선의 허용 거리(패널 px)와 반으로 나누는 깊이 상한이다.
inline constexpr float WireFlatnessTolerance = 0.25f;
inline constexpr int32 MaxWireSubdivisionDepth = 8;
// hover 판정(UE SplineHoverTolerance·SplineCloseTolerance, 표본 선분 16개)이다.
inline constexpr float GraphWireHoverTolerance = 2.0f;
inline constexpr float GraphWireCloseTolerance = 6.0f;
inline constexpr int32 GraphWireHoverSegments = 16;
// Hermite 접선이 곡선 bbox를 넘어 미는 최대 비율이다(t = 1/3에서 4/27).
inline constexpr float GraphWireTangentBoundsFactor = 4.0f / 27.0f;

// cubic Bezier 제어점 넷이다(points[0] 시작, points[3] 끝).
struct GraphWireCurve {
    Vec2 points[4]{};
};

// 시작–끝 점 사이 Hermite 접선이다(UE ComputeSplineTangent). 앞으로는 가로·세로 차를 각각 1000까지
// 자른 뒤 (1, 0)·(1, 0) 배율 합, 뒤로는 200까지 자른 뒤 (2, 0)·(1.5, 0) 배율 합이다.
//
// 사용 예:
//   const Vec2 tangent = ComputeWireTangent({0, 0}, {300, 50}); // (350, 0)
ROCKS_GRAPHVIEW_API Vec2 ComputeWireTangent(Vec2 start, Vec2 end) noexcept;

// 시작–끝 점의 연결선 곡선이다. 시작 쪽 접선은 startDirection이 출력이면 +접선, 입력이면 −접선이고,
// 끝 쪽은 endDirection이 입력이면 +접선, 출력이면 −접선이다(UE Params.StartDirection·EndDirection —
// 입력 핀에서 끄는 미리보기 선은 시작이 입력이다). Hermite(P0·T0, P1·T1)를 Bezier로 바꾼다(P0 +
// T0/3, P1 − T1/3 — Slate DrawElementTypes와 같다).
ROCKS_GRAPHVIEW_API GraphWireCurve ComputeWireCurve(
    Vec2 start, Vec2 end, nodegraph::PinDirection startDirection = nodegraph::PinDirection::Output,
    nodegraph::PinDirection endDirection = nodegraph::PinDirection::Input) noexcept;

// 곡선 위 t(0–1) 점이다.
ROCKS_GRAPHVIEW_API Vec2 EvaluateWireCurve(const GraphWireCurve& curve, float t) noexcept;

// 곡선을 감싸는 상자다(두 끝점과 접선 4/27 기여점 — UE 겹침 판정 bbox). 화면 밖 선 거르기와 hover
// 선 거르기에 쓴다.
ROCKS_GRAPHVIEW_API Box2<float> ComputeWireBounds(const GraphWireCurve& curve) noexcept;

// 곡선을 선분 점 목록으로 바꾼다(첫 점은 시작, 끝 점은 끝). 제어점이 현에서 WireFlatnessTolerance
// 안이 될 때까지 반으로 나누고 깊이는 MaxWireSubdivisionDepth까지다. out은 비우고 채운다.
//
// 사용 예:
//   Array<Vec2> points(allocator);
//   if (auto flattened = FlattenWireCurve(curve, points); !flattened) { return flattened; }
//   (void)list.TryAddLines(geometry, points.View(), style, layer);
//
// 오류: 비유한 제어점 InvalidArgument, 할당 실패(out은 비워진 채일 수 있다).
ROCKS_GRAPHVIEW_API Result<void> FlattenWireCurve(const GraphWireCurve& curve,
                                                  Array<Vec2>& out) noexcept;

// 연결선 hover 판정 결과다(UE CheckSplineConnectionOverlapWithCursor).
struct GraphWireHover {
    // 가장 가까운 곡선 점까지 거리²다(bbox 밖이면 판정하지 않아 FLT 최대).
    float distanceSquared = 0.0f;
    // 가장 가까운 점에서 시작·끝점까지 거리²다(가까운 끝 고르기 — UE ComputeBestPin).
    float startDistanceSquared = 0.0f;
    float endDistanceSquared = 0.0f;
    // 거리 < 허용 거리(2 + 두께/2)다.
    bool hover = false;
    // 거리 < 허용 거리 + close 6이다(연결선 근처의 다른 동작을 막는 dead zone 표지).
    bool closeToSpline = false;
};

// point(패널)가 두께 thickness 연결선 위인지 본다. bbox를 허용 거리 + close만큼 넓혀 먼저 거르고,
// 곡선 위 17점(선분 16개)에서 선분마다 가장 가까운 점을 구한다.
ROCKS_GRAPHVIEW_API GraphWireHover TestWireHover(const GraphWireCurve& curve, Vec2 point,
                                                 float thickness) noexcept;

} // namespace rocks::editor
