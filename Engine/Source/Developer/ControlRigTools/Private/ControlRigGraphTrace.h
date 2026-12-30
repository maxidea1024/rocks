#pragma once

#include <Base/Types.h>
#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphReadView.h>

namespace rocks {

// 그래프 하나의 노드 하나의 핀이다. 문서를 가리킨다.
struct ControlRigGraphPin {
    const nodegraph::Graph* graph = nullptr;
    const nodegraph::GraphNode* node = nullptr;
    Name pin;

    bool IsNone() const noexcept {
        return node == nullptr;
    }
};

// 펴지 않은 문서에서 재경유와 접힌 그래프의 경계를 지나 실제로 주고받는 핀을 찾는다. scope는
// 살펴보는 그래프다. scope 안의 접힌 그래프에는 들어가고, scope의 경계 노드에서는 멈춘다. 그때의
// 핀은 그 경계 노드의 것이다(IsBoundary).
//
// 문서는 정규 순서이고 불변식을 지킨 것이다.
class ControlRigGraphTrace {
public:
    ControlRigGraphTrace(const nodegraph::GraphReadView& view, const nodegraph::Graph& scope,
                         Allocator& scratch) noexcept;

    // 출력 핀 from이 닿는 입력 핀들을 out의 끝에 더한다. passed가 있으면 지나간 접은 노드와 접힌
    // 그래프의 출력의 핀을 더한다. 오류: 할당 실패.
    Result<void> TargetsOf(const ControlRigGraphPin& from, Array<ControlRigGraphPin>& out,
                           Array<ControlRigGraphPin>* passed = nullptr) noexcept;

    // 입력 핀 to에 값을 주는 출력 핀이다. 없으면 비어 있다. last는 따라가다 멈춘 입력 핀이다. 바로
    // 이은 것이 없으면 to다.
    ControlRigGraphPin SourceOf(const ControlRigGraphPin& to,
                                ControlRigGraphPin& last) const noexcept;

    // node의 실행 입력이다. 값 노드와 이벤트처럼 없는 노드면 비어 있다. 오류: 핀을 셀 수 없는 노드,
    // 할당 실패.
    Result<ControlRigGraphPin> ExecutionInputOf(const ControlRigGraphPin& node) const noexcept;

    // 실행 출력 from에서 시작하는 줄의 끝이다. 갈라지는 노드에서는 마지막 출력으로 간다. 그 앞의
    // 출력들을 모두 돈 뒤에 도는 것이다.
    //
    // - scope의 경계에 닿으면 그 경계 노드의 입력 핀이다.
    // - 다음이 없으면 이어지지 않은 출력 핀이다.
    // - 실행 출력이 없는 노드에서 끝나면 그 노드이고 핀은 비어 있다.
    //
    // 오류: 핀을 셀 수 없는 노드, 할당 실패.
    Result<ControlRigGraphPin> LineEnd(ControlRigGraphPin from) noexcept;

    // 핀이 scope의 경계 노드의 것인지다.
    bool IsBoundary(const ControlRigGraphPin& pin) const noexcept;

    // 접은 노드 owner의 그래프다. 없으면 nullptr이다.
    const nodegraph::Graph* ChildOf(const nodegraph::GraphNode& owner) const noexcept;

    // 접힌 그래프의 시작이나 끝의 노드다. 없으면 nullptr이다.
    const nodegraph::GraphNode* InputOf(const nodegraph::Graph& graph) const noexcept;
    const nodegraph::GraphNode* OutputOf(const nodegraph::Graph& graph) const noexcept;

private:
    // 접힌 그래프 graph의 접은 노드의 pin이다. 없으면 비어 있다.
    ControlRigGraphPin OwnerPin(const nodegraph::Graph& graph, Name pin) const noexcept;
    // 연결을 받은 입력 핀 to에서 다음에 볼 출력 핀이다. to가 실제 노드이거나 scope의 경계면 비어
    // 있고 isEnd가 참이다. 이어 갈 곳이 없으면 isEnd도 거짓이다.
    ControlRigGraphPin Pass(const ControlRigGraphPin& to, bool& isEnd) const noexcept;

    const nodegraph::GraphReadView& view_;
    const nodegraph::Graph& scope_;
    Name rerouteIn_;
    Name rerouteOut_;
    // 돌아오는 연결이 있는 문서에서 멈추는 수다.
    usize maxSteps_ = 1;
    Array<nodegraph::GraphEdge> edges_;
};

} // namespace rocks
