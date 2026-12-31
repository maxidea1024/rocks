#pragma once

#include <Base/Guid.h>
#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Result.h>
#include <GraphView/GraphNodeToolTip.h>
#include <GraphView/GraphPinPresenter.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

class AnimationGraphCatalog;

} // namespace rocks

namespace rocks::editor {

// 상태 기계 그래프의 노드마다 달라지는 모양을 정한다(Docs/Design/AnimationGraph 25.2절): 전이의
// 그림과 작은 표시, 끈 전이, 나란히 놓는 차례, 별칭과 함께 밝힐 상태. 상태 기계 노드의 툴팁도 쓴다.
// 캔버스마다 하나를 만든다.
//
// 사용 예:
//   auto presenter = SharedPtr<AnimationGraphPresenter>::TryMake(allocator, allocator,
//                                                                nodes.Documents().Catalog());
//   canvas->SetPinPresenter(SharedPtr<GraphPinPresenter>(presenter.Value()));
//   canvas->SetPinPresenter({});   // catalog를 놓기 전
//
// 수명: allocator와 catalog는 이 객체보다 오래 산다. UI 스레드 전용이다.
class AnimationGraphPresenter final : public GraphPinPresenter {
public:
    AnimationGraphPresenter(Allocator& allocator, const AnimationGraphCatalog& catalog) noexcept
        : catalog_(catalog), transitions_(allocator), scratch_(allocator) {
    }

    bool Update(const nodegraph::GraphReadView& view, Guid graph) noexcept override;

    // 핀의 모양은 바꾸지 않는다.
    void Present(const GraphPinPresentationQuery& query,
                 GraphPinPresentation& out) const noexcept override;

    void PresentNode(const nodegraph::GraphReadView& view, const nodegraph::GraphNode& node,
                     GraphNodePresentation& out) const noexcept override;

    // 별칭이 가리키는 상태다.
    Result<void> CollectRelatedNodes(const nodegraph::GraphReadView& view,
                                     const nodegraph::GraphNode& node,
                                     Array<Guid>& out) const noexcept override;

    bool HasNodeToolTips() const noexcept override {
        return true;
    }

    // 전이, 상태, 분기점, 별칭, 상태 기계의 툴팁이다. 그 밖의 노드는 거짓이다.
    Result<bool> DescribeNodeToolTip(const nodegraph::GraphReadView& view,
                                     const nodegraph::GraphNode& node,
                                     GraphNodeToolTip& out) const noexcept override;

    // 같은 catalog를 쓰는 새 presenter다.
    Result<SharedPtr<GraphPinPresenter>> MakeSibling(Allocator& allocator) const noexcept override;

private:
    // 보이는 그래프의 전이 하나다. 읽을 수 없는 전이는 없다.
    struct Transition {
        Guid node;
        int64 priority = 0;
        // 저장된 AnimationTransitionMode다. 모르는 값일 수 있다.
        int64 mode = 0;
        bool automatic = false;
        bool disabled = false;

        bool operator==(const Transition& other) const noexcept = default;
    };

    Result<void> ReadTransitions(const nodegraph::GraphReadView& view) noexcept;
    Result<Transition> ReadTransition(const nodegraph::GraphNode& node) const noexcept;
    const Transition* FindTransition(Guid node) const noexcept;
    Result<void> DescribeTransition(const nodegraph::GraphReadView& view,
                                    const nodegraph::GraphNode& node,
                                    GraphNodeToolTip& out) const noexcept;
    Result<void> DescribeAlias(const nodegraph::GraphReadView& view,
                               const nodegraph::GraphNode& node,
                               GraphNodeToolTip& out) const noexcept;
    // state에서 나가는 전이의 우선순위가 서로 다른지다.
    bool HasMixedPriorities(const nodegraph::Graph& graph, Guid state) const noexcept;

    const AnimationGraphCatalog& catalog_;
    // 마지막 Update의 그래프다.
    Guid graph_;
    // 노드의 id 순이다.
    Array<Transition> transitions_;
    // 새로 읽는 동안 쓴다. 갱신마다 할당하지 않는다.
    Array<Transition> scratch_;
};

} // namespace rocks::editor
