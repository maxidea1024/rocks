#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

// 아직 문서에 없는 연결 하나다. 이으려는 것을 미리 볼 때 쓴다. to로 들어오던 연결은 없는 것으로
// 본다.
struct ControlRigPendingEdge {
    nodegraph::PinRef from;
    nodegraph::PinRef to;
    // from에서 나가던 연결도 없는 것으로 보는지다. 실행 출력이 그렇다.
    bool replacesOutput = false;
};

// 재경유를 지나 실제로 값을 주고받는 핀을 찾는다. pending이 있으면 이은 뒤의 모습을 본다.
class ControlRigGraphLinks {
public:
    ControlRigGraphLinks(const nodegraph::GraphReadView& view, const nodegraph::Graph& graph,
                         const Optional<ControlRigPendingEdge>& pending,
                         Allocator& scratch) noexcept
        : view_(view), graph_(graph), pending_(pending), edges_(scratch), visited_(scratch) {
    }

    // 입력 핀 to에 값을 주는 핀이다. 이어진 것이 없거나 재경유에서 끊기면 비어 있다. last가 있으면
    // 따라가다 멈춘 핀을 적는다. 끊긴 재경유거나 to다.
    Optional<nodegraph::PinRef> SourceOf(nodegraph::PinRef to,
                                         nodegraph::PinRef* last = nullptr) const noexcept;

    // 출력 핀 from의 값을 받는 핀들을 out에 더한다. forked는 하나보다 많은 곳으로 나가는 핀이
    // 있으면 참이 된다. 오류: 할당 실패.
    Result<void> TargetsOf(nodegraph::PinRef from, Array<nodegraph::PinRef>& out,
                           bool& forked) noexcept;

    bool IsReroute(Guid node) const noexcept;

private:
    const nodegraph::GraphReadView& view_;
    const nodegraph::Graph& graph_;
    const Optional<ControlRigPendingEdge>& pending_;
    Array<nodegraph::GraphEdge> edges_;
    Array<nodegraph::PinRef> visited_;
};

} // namespace rocks
