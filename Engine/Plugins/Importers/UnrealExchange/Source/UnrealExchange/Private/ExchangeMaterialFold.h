#pragma once

#include <Base/NumericLimits.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Vector2.h>
#include <Core/Result.h>
#include <Core/Text/StringView.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/NodeTypeRegistry.h>

// 머티리얼 그래프 번역의 하위 그래프 접기다(Docs/Design/UnrealExchange 8.7절 14번 UX4b1b4a 2·4·7).
// 번역기가 UE Composite·PinBase·핀 reroute를 읽어 계획을 만들고, 이 단계가 평탄 번역 결과(주
// 그래프 하나)를 Composite마다 Graph.Collapsed와 하위 그래프로 접는다.
namespace rocks::exchange_material_graph {

constexpr usize NoIndex = NumericLimits<usize>::Max();

// 평탄 그래프 노드 하나의 접기 종류다.
enum class FoldSlotKind : uint8 {
    // UE 노드다(composite 하위 그래프, NoIndex면 주 그래프).
    Node,
    // 임포터 노드(mask·상수·출력·domain 변환)다 — 출력이 이어진 받는 끝의 그래프로 간다.
    Helper,
    // 입력 쪽 핀 reroute다(노드를 없애고 간선 끝을 Graph.Collapsed·Graph.Input의 key로 바꾼다).
    InputPin,
    // 출력 쪽 핀 reroute다(Graph.Output·Graph.Collapsed의 key).
    OutputPin
};

struct FoldSlot {
    FoldSlotKind kind = FoldSlotKind::Helper;
    usize composite = NoIndex;
    Name key;
    // 진단 detail로 쓰는 내보낸 노드 번호다(임포터 노드는 NoIndex).
    usize source = NoIndex;
};

// Composite 하나다.
struct FoldComposite {
    explicit FoldComposite(Allocator& allocator) noexcept : inputs(allocator), outputs(allocator) {
    }

    usize source = NoIndex;
    // 부모 Composite 번호다(NoIndex면 주 그래프).
    usize parent = NoIndex;
    Guid node;
    Vec2 position;
    // Composite 노드의 layout 부가 값이다(UE bCollapsed·bCommentBubbleVisible·Desc).
    bool collapsed = false;
    bool bubbleVisible = false;
    StringView bubble;
    Guid graph;
    StringView title;
    Guid inputNode;
    Vec2 inputPosition;
    Guid outputNode;
    Vec2 outputPosition;
    Array<nodegraph::GraphBoundaryPin> inputs;
    Array<nodegraph::GraphBoundaryPin> outputs;
};

// 하위 그래프 안 주석이다.
struct FoldComment {
    Guid id;
    usize composite = NoIndex;
};

struct FoldPlan {
    explicit FoldPlan(Allocator& allocator) noexcept
        : composites(allocator), slots(allocator), comments(allocator) {
    }

    Array<FoldComposite> composites;
    // 주 그래프 nodes와 같은 번호다.
    Array<FoldSlot> slots;
    Array<FoldComment> comments;
};

// plan대로 document(주 그래프 하나)·layout을 접는다. composites가 비면 바꾸지 않는다. 바뀐 간선의
// 두 끝이 다른 그래프면 문서를 바꾸기 전에 InvalidArgument이고 corruptSource에 받는 노드(임포터
// 노드면 내는 노드)의 내보낸 번호를 둔다. 오류: 할당 실패, 계획과 문서가 맞지 않음(InvalidArgument
// — corruptSource NoIndex, 노드·layout 번호 불일치 포함).
Result<void> FoldMaterialSubgraphs(const FoldPlan& plan,
                                   const nodegraph::NodeTypeRegistry& registry,
                                   nodegraph::GraphDocument& document,
                                   nodegraph::GraphDocumentLayout& layout, Allocator& allocator,
                                   usize& corruptSource) noexcept;

} // namespace rocks::exchange_material_graph
