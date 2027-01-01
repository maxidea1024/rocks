#pragma once

#include "ControlRigCompileDocument.h"
#include "ControlRigGraphLinks.h"

#include <Base/NumericLimits.h>
#include <ControlRigTools/ControlRigSourceNode.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Optional.h>
#include <Core/Result.h>
#include <NodeGraph/GraphFlatten.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

// 컴파일하는 그래프 하나를 준비한 것이다: 접힌 그래프를 펴고 찾기를 만든다. 주 그래프와 함수마다
// 하나씩 있고, 함수를 여러 번 불러도 하나다(Docs/Design/ControlRig 16.6절).
class ControlRigCompileGraph {
public:
    static constexpr uint32 NoNode = NumericLimits<uint32>::Max();

    ControlRigCompileGraph(const ControlRigCompileDocument& document, Guid graph,
                           Allocator& allocator) noexcept
        : document_(document), id_(graph), allocator_(allocator), flat_(allocator),
          owners_(allocator) {
    }

    ControlRigCompileGraph(const ControlRigCompileGraph&) = delete;
    ControlRigCompileGraph& operator=(const ControlRigCompileGraph&) = delete;

    // 펼 수 없으면 problems에 까닭이 있고, 그때 이 객체는 쓸 수 없다. 오류: 문서에 그래프가 없음
    // NotFound, 이름과 할당의 오류.
    Result<void> Prepare(const nodegraph::NodeTypeRegistry& registry,
                         Array<nodegraph::FlattenProblem>& problems) noexcept;

    const ControlRigCompileDocument& Document() const noexcept {
        return document_;
    }

    // 문서의 그래프의 id다.
    Guid Id() const noexcept {
        return id_;
    }

    const nodegraph::GraphReadView& View() const noexcept {
        return *view_;
    }

    // 편 그래프다.
    const nodegraph::Graph& Source() const noexcept {
        return *graph_;
    }

    ControlRigGraphLinks& Links() const noexcept {
        return *links_;
    }

    // Source().nodes의 번호다. 없으면 NoNode다.
    uint32 IndexOf(Guid node) const noexcept;

    // 노드가 온 문서의 자리다. Constant로 바꾼 값이면 값이 적힌 노드이고, pin도 그 핀으로 바꾼다.
    ControlRigSourceNode SourceOf(Guid node, Name* pin = nullptr) const noexcept;

private:
    const ControlRigCompileDocument& document_;
    const Guid id_;
    Allocator& allocator_;
    // 접힌 그래프가 있을 때만 쓴다. 그래프는 하나다.
    nodegraph::GraphDocument flat_;
    // 노드의 id 차례다.
    Array<nodegraph::FlattenedNodeOwner> owners_;
    Optional<nodegraph::GraphReadView> view_;
    const nodegraph::Graph* graph_ = nullptr;
    const Optional<ControlRigPendingEdge> nothingPending_{};
    // 찾는 동안 쓰는 임시 배열이 들어 있다.
    mutable Optional<ControlRigGraphLinks> links_;
};

} // namespace rocks
