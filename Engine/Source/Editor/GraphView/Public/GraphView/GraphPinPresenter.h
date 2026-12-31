#pragma once

#include <Base/Guid.h>
#include <Core/Containers/Array.h>
#include <Core/Math/Color.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <GraphView/GraphNodePresentation.h>
#include <GraphView/GraphNodeToolTip.h>
#include <GraphView/GraphPinPresentation.h>
#include <NodeGraph/GraphNodeTitle.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks::editor {

// 그래프 밖의 상태(에셋 설정 등)로 핀의 보임·흐림·이름·툴팁과 노드의 제목색을 정하는 편집기의
// 처리기다(Docs/Design/ NodeGraph 11.4.2절 개정 44 — UE
// SGraphNodeMaterialResult::CreatePinWidgets·UMaterialGraph:: IsInputActive).
// GraphCanvas::SetPinPresenter가 건다. 소유 스레드에서 불리고, 부르는 동안 문서를 고치지 않는다.
//
// 사용 예:
//   class ResultPins final : public GraphPinPresenter {
//       bool Update(const nodegraph::GraphReadView& view, Guid graph) noexcept override {
//           const State next = Compute(view, graph);
//           const bool changed = !(next == state_);
//           state_ = next;
//           return changed;
//       }
//       void Present(const GraphPinPresentationQuery& query,
//                    GraphPinPresentation& out) const noexcept override {
//           out.hidden = query.node.type == resultType_ && !state_.Shows(query.pin.key);
//       }
//   };
//   (void)canvas->SetPinPresenter(presenter);   // 바깥 상태가 바뀌면 RefreshPinPresentation()
class GraphPinPresenter {
public:
    virtual ~GraphPinPresenter() noexcept = default;

    // 노드를 맞추기 전에 한 번 불린다(그래프가 바뀌었거나 RefreshPinPresentation을 부른 배치). 핀
    // 모양을 정하는 상태를 다시 계산하고, 앞과 다르면 참을 돌려준다 — 캔버스가 노드를 모두 다시
    // 채운다. graph는 보이는 그래프다.
    virtual bool Update(const nodegraph::GraphReadView& view, Guid graph) noexcept = 0;

    // 핀 하나의 모양을 out에 쓴다(기본 모양으로 들어온다). 마지막 Update의 상태로 답한다. 서술에
    // 있는 핀만 묻는다(고아 핀·자리 노드 핀은 늘 보인다).
    virtual void Present(const GraphPinPresentationQuery& query,
                         GraphPinPresentation& out) const noexcept = 0;

    // 노드 제목의 색이다(빈 값이면 등록부 — GraphVisualRegistry의 색, UE
    // UEdGraphNode::GetNodeTitleColor). 그래프의 내용으로 정하는 색에 쓴다. 마지막 Update의 상태로
    // 답하고, 색이 바뀌면 Update가 참을 돌려준다. 자리 노드는 묻지 않는다.
    virtual Optional<LinearColor> TitleColor(const nodegraph::GraphNode& node) const noexcept {
        (void)node;
        return {};
    }

    // 도메인이 정한 노드 제목(nodegraph::ReadGraphNodeTitle)을 고친다. 문서만으로는 알 수 없는
    // 이름(에셋 이름 등)을 더할 때 쓴다. 마지막 Update의 상태로 답하고, 바깥 이름이 바뀌면
    // RefreshPinPresentation을 부르고 Update가 참을 돌려준다. 자리 노드는 묻지 않는다. 오류: 할당
    // 실패.
    virtual Result<void> AdjustTitle(const nodegraph::GraphReadView& view,
                                     const nodegraph::GraphNode& node,
                                     nodegraph::GraphNodeTitle& title) const noexcept {
        (void)view;
        (void)node;
        (void)title;
        return Result<void>::Success();
    }

    // 노드마다 달라지는 모양을 고친다(11.4.23절 GD-V167). 등록부에 상자가 아닌 꼴로 등록한 종류만
    // 묻는다. out은 종류의 모양으로 들어온다. 마지막 Update의 상태로 답하고, 모양이 바뀌면 Update가
    // 참을 돌려준다.
    virtual void PresentNode(const nodegraph::GraphReadView& view, const nodegraph::GraphNode& node,
                             GraphNodePresentation& out) const noexcept {
        (void)view;
        (void)node;
        (void)out;
    }

    // 포인터를 node에 올렸을 때 함께 올린 모양으로 보일 노드를 out에 더한다(GD-V171). 간선으로
    // 알 수 있는 것은 캔버스가 찾으므로 도메인만 아는 것을 준다. 보이는 그래프에 없는 id는
    // 무시한다. 오류: 할당 실패.
    virtual Result<void> CollectRelatedNodes(const nodegraph::GraphReadView& view,
                                             const nodegraph::GraphNode& node,
                                             Array<Guid>& out) const noexcept {
        (void)view;
        (void)node;
        (void)out;
        return Result<void>::Success();
    }

    // 노드의 툴팁을 주는지다(GD-V174). 참이면 노드에 머물 때 DescribeNodeToolTip을 묻는다.
    virtual bool HasNodeToolTips() const noexcept {
        return false;
    }

    // node의 툴팁을 out에 쓴다. 뜰 때마다 한 번 묻는다. 거짓이면 out을 버리고 띄우지 않는다. 노드의
    // 진단은 캔버스가 맨 위에 더하므로 쓰지 않는다. 오류: 할당 실패.
    virtual Result<bool> DescribeNodeToolTip(const nodegraph::GraphReadView& view,
                                             const nodegraph::GraphNode& node,
                                             GraphNodeToolTip& out) const noexcept {
        (void)view;
        (void)node;
        (void)out;
        return Result<bool>::Success(false);
    }

    // 다른 캔버스에 달 같은 처리기를 새로 만든다. 툴팁의 작은 그림이 쓴다. null이면 그 캔버스는
    // 처리기 없이 보인다. allocator는 만든 것보다 오래 산다. 오류: 할당 실패.
    virtual Result<SharedPtr<GraphPinPresenter>> MakeSibling(Allocator& allocator) const noexcept {
        (void)allocator;
        return Result<SharedPtr<GraphPinPresenter>>::Success({});
    }
};

} // namespace rocks::editor
