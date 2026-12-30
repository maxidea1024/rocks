#pragma once

#include <Core/Containers/Span.h>
#include <Core/Math/Color.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphPinTypeColor.h>

namespace rocks::editor {

// 연결선 색을 정하는 방식이다(Docs/Design/NodeGraph 11.4절 NG5b — UE 도메인별 연결선 정책).
enum class GraphWireColorMode : uint8 {
    // 출력 핀 색이다(데이터는 핀 타입 색, 흐름은 흐름 색 — UE Kismet 정책).
    OutputPin,
    // 도메인이 정한 한 색이다(UE 머티리얼 정책 — schema Active 색).
    Fixed
};

// UE GraphEditorSettings·UEdGraphNode 기본 색이다(공통 기본 — 도메인이 등록하지 않은 값).
inline constexpr LinearColor GraphDefaultPinColor{0.75f, 0.6f, 0.4f, 1.0f};
inline constexpr LinearColor GraphWildcardPinColor{0.22f, 0.1958f, 0.1958f, 1.0f};
inline constexpr LinearColor GraphFlowPinColor{1.0f, 1.0f, 1.0f, 1.0f};
inline constexpr LinearColor GraphDefaultNodeTitleColor{0.4f, 0.62f, 1.0f, 1.0f};
// 자리 노드·핀 목록을 읽지 못한 노드의 제목과 고아 핀 색이다(UE 사용 중단 노드·고아 핀 빨강).
inline constexpr LinearColor GraphErrorColor{1.0f, 0.0f, 0.0f, 1.0f};
// hover 약화 섞기 비율 기본이다(UE Kismet 0.8 — 머티리얼은 0.4).
inline constexpr float GraphDefaultHoverDeemphasisDarkFraction = 0.8f;

// 도메인 하나의 그래프 색 테이블이다(GraphVisualRegistry::RegisterDomain이 복사해 쥔다).
//
// 사용 예(머티리얼 편집기):
//   const LinearColor pinColors[] = {floatColor, vectorColor};
//   GraphDomainVisuals visuals;
//   visuals.domain = materialDomain;
//   visuals.pinTypeColors = pinColors;
//   visuals.wireColorMode = GraphWireColorMode::Fixed;
//   visuals.hoverDeemphasisDarkFraction = 0.4f;
//   (void)registry.RegisterDomain(visuals);
struct GraphDomainVisuals {
    Name domain;
    // PinTypeId 색인 핀 색이다. 테이블보다 큰 id는 defaultPinColor다.
    Span<const LinearColor> pinTypeColors;
    LinearColor defaultPinColor = GraphDefaultPinColor;
    // UnresolvedPinType(wildcard) 색이다.
    LinearColor wildcardPinColor = GraphWildcardPinColor;
    LinearColor flowPinColor = GraphFlowPinColor;
    LinearColor nodeTitleColor = GraphDefaultNodeTitleColor;
    GraphWireColorMode wireColorMode = GraphWireColorMode::OutputPin;
    // Fixed 방식의 연결선 색이다.
    LinearColor wireColor = GraphFlowPinColor;
    // Fixed 방식에서 핀 타입별로 wireColor 대신 쓰는 색이다(개정 37·38 — UE 머티리얼 Substrate
    // 연결선). 출력 핀 타입을 먼저 보고 없으면 입력 핀 타입을 본다. 같은 타입이 두 번이거나
    // UnresolvedPinType(끌기 미리보기의 "입력 없음" 표시 값 — 개정 39)이 있으면 등록이
    // InvalidArgument다. OutputPin 방식은 보지 않는다.
    Span<const GraphPinTypeColor> wireTypeColors;
    // 연결되지 않은 데이터 핀의 타입 색이다(개정 38 — UE Substrate 핀은 연결되지 않았을 때만
    // Substrate 색). 핀별 색·노드별 타입 색이 앞선다. 같은 타입이 두 번이거나 UnresolvedPinType이
    // 있으면 등록이 InvalidArgument다.
    Span<const GraphPinTypeColor> unconnectedPinTypeColors;
    // hover 강조 밖 연결선을 (0, 0, 0, 0.5) 쪽으로 섞는 비율이다(0..1).
    float hoverDeemphasisDarkFraction = GraphDefaultHoverDeemphasisDarkFraction;
};

} // namespace rocks::editor
