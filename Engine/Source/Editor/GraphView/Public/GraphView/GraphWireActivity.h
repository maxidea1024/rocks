#pragma once

#include <Core/Containers/Array.h>
#include <Core/Containers/Span.h>
#include <Core/Delegate.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <GraphView/GraphWireLook.h>
#include <NodeGraph/GraphDocument.h>

// 도는 그래프의 값을 연결선에 보이는 모양이다(Docs/Design/AudioSystem 3.60b.5절 — UE MetaSound의
// Animate Connections). 캔버스는 값의 뜻을 모르고 세기만 받는다.
namespace rocks::editor {

// 가장 센 신호의 굵기는 평소 두께의 이 배수다(UE WireScalarMax).
inline constexpr float GraphWireSignalMaxScale = 4.5f;
// 띠를 나누는 간격(패널 px)과 연결선 하나의 칸 수 상한이다.
inline constexpr float GraphWireRibbonStep = 3.0f;
inline constexpr usize MaxGraphWireRibbonSteps = 1024;

// 돌지 않는 선과 가중의 양 끝의 두께다(패널 px — UE AnimGraphConnectionDrawingPolicy).
inline constexpr float GraphIdleWireThickness = 1.5f;
inline constexpr float GraphWeightWireMinThickness = 3.5f;
inline constexpr float GraphWeightWireMaxThickness = 6.0f;

enum class GraphWireActivityKind : uint8 {
    // 평소 모양이다.
    None,
    // 흐르는 신호다. history의 크기가 굵기가 된다.
    Signal,
    // 값 하나다. level이 0이면 흐리고 1이면 평소 색이다.
    Value,
    // 돌지 않는다. 가늘고 흐리다(Docs/Design/NodeGraph 11.4.24절 GD-V180).
    Idle,
    // 가중이다. level이 클수록 굵고 밝다.
    Weight
};

// 연결선 하나의 세기다. history는 이 값을 준 쪽이 쥐고, 그리기가 끝날 때까지 산다.
struct GraphWireActivity {
    GraphWireActivityKind kind = GraphWireActivityKind::None;
    // 0에서 1까지다(넘으면 자른다). Value와 Weight가 쓴다.
    float level = 0.0f;
    // 0에서 1까지의 크기다. 첫 칸이 가장 최근이고 출력 핀 쪽이다. Signal만 쓴다.
    Span<const float> history;
};

// 화면 안 연결선마다 그릴 때 부른다. 끈 노드에 닿은 선은 묻지 않는다. 끈 노드의 통과 핀에 닿은 선은
// 끈 모양이 아니므로 묻는다. 처리기 안에서 캔버스를 바꾸지 않는다.
using GraphWireActivitySource = Delegate<GraphWireActivity(const nodegraph::GraphEdge&)>;

// Value 연결선의 색과 Idle, Weight 연결선의 색과 두께를 정한다. 나머지 종류는 look 그대로다.
ROCKS_GRAPHVIEW_API GraphWireLook ApplyWireActivity(const GraphWireLook& look,
                                                    const GraphWireActivity& activity) noexcept;

// Signal 연결선의 띠다. 두 가장자리는 같은 수의 점이고 triangles는 그 사이를 채운다.
struct GraphWireRibbon {
    explicit GraphWireRibbon(Allocator& allocator) noexcept
        : upper(allocator), lower(allocator), triangles(allocator) {
    }

    // 가장 센 칸의 크기다. 0이면 그릴 띠가 없고 배열은 비었다.
    float peak = 0.0f;
    Array<Vec2> upper;
    Array<Vec2> lower;
    Array<Vec2> triangles;
};

// 가장자리 선의 두께다. 띠의 가장자리는 이 선의 가운데라 띠 전체 굵기에 들어 있다.
inline constexpr float GraphWireRibbonEdgeThickness = 1.0f;

// points(출력 핀에서 입력 핀까지 나눈 선, origin 기준)를 따라가는 띠를 만든다. history가 선 전체에
// 고르게 펴진다. 굵기는 thickness + range × 크기다. 길이가 없거나 크기가 모두 0이면 빈 띠다. 오류:
// 할당 실패.
//
// 사용 예:
//   auto built = BuildWireRibbon(segments.points.View(), start, activity.history, look.thickness,
//                                look.thickness * (GraphWireSignalMaxScale - 1.0f), ribbon);
ROCKS_GRAPHVIEW_API Result<void> BuildWireRibbon(Span<const Vec2> points, Vec2 origin,
                                                 Span<const float> history, float thickness,
                                                 float range, GraphWireRibbon& ribbon) noexcept;

} // namespace rocks::editor
