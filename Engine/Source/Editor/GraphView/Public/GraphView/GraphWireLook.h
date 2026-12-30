#pragma once

#include <Core/Math/Color.h>
#include <NodeGraph/GraphDocument.h>

namespace rocks::editor {

// 연결선 색·두께 계산이다(Docs/Design/NodeGraph 11.4절 NG5b2·GD-V15 — UE
// FKismetConnectionDrawingPolicy::DetermineWiringStyle·FConnectionDrawingPolicy::ApplyHoverDeemphasis).

// 기본 두께다(패널 px — 데이터 2는 Docs/Design/MaterialEditor 3장 MEG7, 흐름 2.5는 UE
// DefaultExecutionWireThickness. UE 데이터 기본 1.5보다 굵게).
inline constexpr float GraphDataWireThickness = 2.0f;
inline constexpr float GraphFlowWireThickness = 2.5f;
// 비활성 노드(통과 핀 제외)에 닿은 선의 색 배율과 두께다.
inline constexpr float GraphDisabledWireColorScale = 0.5f;
inline constexpr float GraphDisabledWireThickness = 0.5f;
// 쓰이지 않는 핀에 닿은 선의 색이다(UE 머티리얼 InactivePinColor — 두께는 그대로).
inline constexpr LinearColor GraphInactiveWireColor{0.05f, 0.05f, 0.05f, 1.0f};
// hover 강조 시간 곡선이다: hover 뒤 0.75초 기다렸다가 0.6초 동안 SmoothStep.
inline constexpr double GraphWireHoverFadeDelay = 0.75;
inline constexpr double GraphWireHoverFadePeriod = 0.6;
// 강조 선 두께 배율(두께 < 2.5면 3.5, 아니면 2.5)과 흰색 섞기 비율이다.
inline constexpr float GraphWireEmphasisThinLimit = 2.5f;
inline constexpr float GraphWireEmphasisThinScale = 3.5f;
inline constexpr float GraphWireEmphasisThickScale = 2.5f;
inline constexpr float GraphWireEmphasisLightFraction = 0.25f;
// 약화 선이 섞일 색이다.
inline constexpr LinearColor GraphWireDarkenedColor{0.0f, 0.0f, 0.0f, 0.5f};
inline constexpr LinearColor GraphWireLightenedColor{1.0f, 1.0f, 1.0f, 1.0f};

// 연결선 하나의 색·두께다.
struct GraphWireLook {
    LinearColor color;
    float thickness = GraphDataWireThickness;
};

// 강조 전 모양이다. baseColor는 도메인 연결선 색(GraphVisualRegistry::WireColor), kind는 출력 핀
// 종류다. orphan이면 빨강, disabledEnd(어느 끝이 비활성 노드이고 그 핀이 통과 핀이 아님)면 색 전체
// ×0.5·두께 0.5다. inactiveEnd(어느 끝이 쓰이지 않는 핀)면 도메인 색 대신 GraphInactiveWireColor다.
ROCKS_GRAPHVIEW_API GraphWireLook ComputeWireLook(LinearColor baseColor, nodegraph::PinKind kind,
                                                  bool orphan, bool disabledEnd,
                                                  bool inactiveEnd = false) noexcept;

// hover 뒤 지난 시간(초)의 강조 비율(0–1)이다(UE SmoothStep(0, 0.6, 지난 시간 − 0.75)).
ROCKS_GRAPHVIEW_API float ComputeWireHoverFraction(double secondsSinceHover) noexcept;

// hover 강조·약화를 적용한다. emphasize면 두께를 배율 쪽으로, 색을 흰색 쪽으로 0.25 섞고, 아니면
// (0, 0, 0, 0.5) 쪽으로 darkFraction 섞는다 — 둘 다 fraction(시간 비율)을 곱한다. hover 집합이
// 비어 있으면 부르지 않는다(원래 모양).
ROCKS_GRAPHVIEW_API GraphWireLook ApplyWireEmphasis(const GraphWireLook& look, bool emphasize,
                                                    float darkFraction, float fraction) noexcept;

} // namespace rocks::editor
