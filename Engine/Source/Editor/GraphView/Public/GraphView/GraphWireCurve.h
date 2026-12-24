#pragma once

#include <Core/Containers/Array.h>
#include <Core/Math/Rect.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <UiCore/CubicSpline.h>

namespace rocks::editor {

// 연결선 곡선 계산이다(Docs/Design/NodeGraph 11.4절 GD-V8·NG5b WirePainter — UE
// UGraphEditorSettings::ComputeSplineTangent·FConnectionDrawingPolicy). 좌표는 패널 단위다(접선이
// 패널 거리로 정해지므로 곡선 모양은 확대에 따라 달라진다 — UE도 창 좌표로 계산한다). 연결선 모양은
// 곡선(기본)과 꺾은선 둘이다(NG5b4 GD-V36).

// 앞으로(끝 x ≥ 시작 x) 가는 선의 가로·세로 차 상한과 접선 배율이다(UE 기본값).
inline constexpr float GraphWireForwardDeltaRange = 1000.0f;
inline constexpr Vec2 GraphWireForwardTangentFromHorizontal{1.0f, 0.0f};
inline constexpr Vec2 GraphWireForwardTangentFromVertical{1.0f, 0.0f};
// 뒤로 가는 선의 상한과 배율이다.
inline constexpr float GraphWireBackwardDeltaRange = 200.0f;
inline constexpr Vec2 GraphWireBackwardTangentFromHorizontal{2.0f, 0.0f};
inline constexpr Vec2 GraphWireBackwardTangentFromVertical{1.5f, 0.0f};
// 곡선을 나눌 때 선분과 곡선의 허용 거리(패널 px)다.
inline constexpr float WireFlatnessTolerance = ui::SplineFlatnessPixels;
// hover 판정(UE SplineHoverTolerance·SplineCloseTolerance, 표본 선분 16개)이다.
inline constexpr float GraphWireHoverTolerance = 2.0f;
inline constexpr float GraphWireCloseTolerance = 6.0f;
inline constexpr int32 GraphWireHoverSegments = 16;
// Hermite 접선이 곡선 bbox를 넘어 미는 최대 비율이다(t = 1/3에서 4/27).
inline constexpr float GraphWireTangentBoundsFactor = 4.0f / 27.0f;
// 두 끝의 접선이 같은 쪽으로 밀 때의 비율이다(한쪽 끝만 뒤집힌 재경유 선 — t = 1/2에서 1/4).
inline constexpr float GraphWireFoldedBoundsFactor = 0.25f;

// 꺾은선의 핀 쪽 꺾임 길이와 꺾임 반경이다(그래프 단위 — 확대 배율을 곱해 패널 px로 쓴다). 기본
// style 기준으로 끝점은 노드 가장자리에서 14 안쪽(핀 slot 여백 10 + 위젯 안쪽 4)이라 꺾임 길이 32면
// 노드 밖으로 18이 보인다. 두 핀의 가로 차가 꺾임 길이 둘보다 짧으면 가운데 선분이 뒤로
// 접힌다(Unity Graph View도 같다).
inline constexpr float GraphWireLineStub = 32.0f;
inline constexpr float GraphWireLineCornerRadius = 6.0f;
// 꺾임 하나를 둥글게 나누는 선분 수다.
inline constexpr int32 GraphWireLineCornerSegments = 6;
// 꺾은선을 둥근 꺾임까지 나눈 점 수 상한이다(시작·끝과 꺾임마다 선분 수 + 1).
inline constexpr usize GraphWireLineMaxPoints = 2 + 2 * (GraphWireLineCornerSegments + 1);

// 연결선 모양이다(NG5b4 GD-V36). Curve는 UE 곡선, Line은 핀에서 수평으로 짧게 나간 뒤 직선으로
// 잇는 꺾은선(Unity Graph View 근사 — 꺾임은 둥글다)이다.
enum class GraphWireShape : uint8 {
    Curve,
    Line
};

// 연결선을 만드는 데 필요한 화면 값이다(모양과 지금 확대 배율 — 꺾은선 꺾임 길이·반경에 곱한다).
struct GraphWireForm {
    GraphWireShape shape = GraphWireShape::Curve;
    float zoom = 1.0f;
};

// 연결선 하나의 모양 자료다. Curve면 cubic Bezier 제어점 넷(points[0] 시작, points[3] 끝), Line이면
// 꺾은선 네 점(시작, 시작 쪽 꺾임, 끝 쪽 꺾임, 끝)과 꺾임 반경(패널 px)이다.
struct GraphWireCurve {
    Vec2 points[4]{};
    GraphWireShape shape = GraphWireShape::Curve;
    float cornerRadius = 0.0f;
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

// 시작–끝 점의 꺾은선이다(GD-V36). 시작 쪽 꺾임은 startDirection이 출력이면 시작 + (stub, 0),
// 입력이면 시작 − (stub, 0)이고, 끝 쪽은 endDirection이 입력이면 끝 − (stub, 0), 출력이면 끝 +
// (stub, 0)이다(곡선 접선 방향 규칙과 같다). cornerRadius는 꺾임 반경이다(나눌 때 이웃 선분 길이의
// 절반으로 줄인다). stub·cornerRadius는 패널 px다(음수면 0).
//
// 사용 예:
//   // 점은 (0,0) (16,0) (184,80) (200,80)이다.
//   const GraphWireCurve line = ComputeWireLine({0, 0}, {200, 80}, 16, 6);
ROCKS_GRAPHVIEW_API GraphWireCurve
ComputeWireLine(Vec2 start, Vec2 end, float stub, float cornerRadius,
                nodegraph::PinDirection startDirection = nodegraph::PinDirection::Output,
                nodegraph::PinDirection endDirection = nodegraph::PinDirection::Input) noexcept;

// form 모양의 연결선이다(Curve면 ComputeWireCurve, Line이면 ComputeWireLine에 GraphWireLineStub·
// GraphWireLineCornerRadius × form.zoom). 그리기·hover·화면 밖 판정이 모두 이것으로 같은 모양을
// 쓴다.
ROCKS_GRAPHVIEW_API GraphWireCurve
ComputeWirePath(Vec2 start, Vec2 end, const GraphWireForm& form,
                nodegraph::PinDirection startDirection = nodegraph::PinDirection::Output,
                nodegraph::PinDirection endDirection = nodegraph::PinDirection::Input) noexcept;

// 곡선 위 t(0–1) 점이다(Line이면 꺾은선 네 점을 길이 비율로 따른다 — 둥근 꺾임은 무시).
ROCKS_GRAPHVIEW_API Vec2 EvaluateWireCurve(const GraphWireCurve& curve, float t) noexcept;

// 곡선을 감싸는 상자다(두 끝점과 접선 4/27 기여점 — UE 겹침 판정 bbox, Line이면 네 점 상자 — 둥근
// 꺾임은 그 안이다). 두 끝의 접선이 같은 쪽으로 밀면 1/4까지 넓힌다(UE bbox는 이때 곡선을 다 감싸지
// 못한다). 화면 밖 선 거르기와 hover 선 거르기에 쓴다.
ROCKS_GRAPHVIEW_API Box2<float> ComputeWireBounds(const GraphWireCurve& curve) noexcept;

// 끝점이 그래프 좌표 start·end인 연결선을 감싸는 상자(그래프 좌표)다. 어느 배율과 모양에서도
// 감싼다(11.4.16절 GD-V136 — 연결선 층의 격자가 등록한다, 두께는 뺀 값이다).
//
// 사용 예:
//   const Box2<float> box = ComputeWireGraphBounds(wire.graphStart, wire.graphEnd,
//                                                  wire.startDirection, wire.endDirection);
ROCKS_GRAPHVIEW_API Box2<float>
ComputeWireGraphBounds(Vec2 start, Vec2 end, nodegraph::PinDirection startDirection,
                       nodegraph::PinDirection endDirection) noexcept;

// 곡선을 선분 점 목록으로 바꾼다(첫 점은 시작, 끝 점은 끝). 제어점이 현에서 WireFlatnessTolerance
// 안이 될 때까지 반으로 나누고 깊이는 MaxSplineSubdivisionDepth까지다(ui::FlattenCubicSpline).
// Line이면 꺾임마다 반경(이웃 선분 길이의 절반 이하) 둥근 꺾임을 GraphWireLineCornerSegments
// 선분으로 나눈다(같은 점이 이어지면 하나만). out은 비우고 채운다.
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
// 곡선 위 17점(선분 16개 — Line이면 둥근 꺾임까지 나눈 선분)에서 선분마다 가장 가까운 점을 구한다.
ROCKS_GRAPHVIEW_API GraphWireHover TestWireHover(const GraphWireCurve& curve, Vec2 point,
                                                 float thickness) noexcept;

} // namespace rocks::editor
