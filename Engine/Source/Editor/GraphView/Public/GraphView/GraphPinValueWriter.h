#pragma once

#include <Core/Delegate.h>
#include <Core/Guid.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <Core/Move.h>
#include <Core/Result.h>
#include <Core/Text/Name.h>
#include <GraphView/GraphPinValueSink.h>
#include <GraphView/GraphViewModel.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphDocument.h>
#include <NodeGraph/GraphPinValue.h>

namespace rocks::nodegraph {

class GraphCommandList;

} // namespace rocks::nodegraph

namespace rocks::editor {

// 입력 핀 하나의 자리다.
struct GraphPinValuePlace {
    Guid graph{};
    Guid node{};
    Name pin{};
};

// 핀 값을 쓸 때 함께 실행할 명령을 더한다(실행 취소 하나로 남는다). 핀 값이 노드의 다른 내용을
// 정하는 도메인이 쓴다: 부를 에셋을 고르면 그 에셋의 핀이 생기는 노드. value가 null이면 기본값으로
// 되돌리는 것이다. 실패하면 값도 쓰지 않는다. 문서를 바꾸지 않는다.
using GraphPinValueFollowUp =
    Delegate<Result<void>(const GraphPinValuePlace& place, const nodegraph::GraphNode& node,
                          const nodegraph::GraphPinValue* value, nodegraph::GraphCommandList& out)>;

// 입력 핀의 값을 문서에 쓴다(Docs/Design/NodeGraph 11.4.7절 GD-V55, 11.4.22절 GD-V165). 노드 위의
// 칸(GraphCanvas)과 Details의 칸(GraphPinValueField)이 함께 쓴다. 값은 도메인 schema의
// 명령(BuildPinValueCommands)이 되고 실행 취소 하나로 남는다. 색처럼 끄는 동안 바뀌는 값은
// Begin–Update–End로 묶는다. 실패는 원인을 로그로 남긴다.
//
// 수명: 주인(owner)이 값으로 쥔다. owner는 모델의 bracket 소유자 표지로만 쓴다. 부서질 때 열린
// bracket은 되돌린다. 소유 스레드 전용이다.
//
// 사용 예:
//   GraphPinValueWriter writer(allocator, this);
//   const GraphPinValueCommit done = writer.Commit(model, {graph, node, pin}, value);
//   if (!done.accepted) { ShowReason(done.reason); }
class ROCKS_GRAPHVIEW_API GraphPinValueWriter {
public:
    GraphPinValueWriter(Allocator& allocator, GraphInteractionOwner owner) noexcept
        : allocator_(allocator), owner_(owner) {
    }

    ~GraphPinValueWriter() noexcept {
        End(false);
    }

    GraphPinValueWriter(const GraphPinValueWriter&) = delete;
    GraphPinValueWriter& operator=(const GraphPinValueWriter&) = delete;

    // 그 뒤의 쓰기에 함께 실행할 명령을 더한다. 빈 delegate면 뗀다.
    void SetFollowUp(GraphPinValueFollowUp&& followUp) noexcept {
        followUp_ = Move(followUp);
    }

    // 함께 실행할 명령을 out에 더한다. 실패는 로그로 남기고 거짓이다.
    bool AddFollowUp(const GraphPinValuePlace& place, const nodegraph::GraphNode& node,
                     const nodegraph::GraphPinValue* value,
                     nodegraph::GraphCommandList& out) const noexcept;

    // 값 하나를 쓴다. 같은 값이면 명령 없이 성공이다.
    GraphPinValueCommit Commit(const SharedPtr<GraphViewModel>& model,
                               const GraphPinValuePlace& place,
                               const nodegraph::GraphPinValue& value) noexcept;
    // 저장한 값을 지워 기본값으로 되돌린다. 저장한 값이 없으면 거짓이다.
    bool Reset(const SharedPtr<GraphViewModel>& model, const GraphPinValuePlace& place) noexcept;

    // 바뀌는 동안의 값이다. Begin이 거짓이면 그 변경은 버린다.
    bool Begin(const SharedPtr<GraphViewModel>& model, Guid node,
               nodegraph::GraphPinValueKind kind) noexcept;
    // 밖에서 bracket을 닫았으면 새로 연다.
    GraphPinValueCommit Update(const SharedPtr<GraphViewModel>& model,
                               const GraphPinValuePlace& place,
                               const nodegraph::GraphPinValue& value) noexcept;
    // 연 모델에 닫는다(그 사이 주인의 모델이 바뀌었어도). 열지 않았으면 아무 일도 없다.
    void End(bool commit) noexcept;

    // Reset의 실행 취소 제목이다(핀 메뉴와 같다).
    static Text ResetTitle() noexcept;

private:
    GraphPinValueCommit Build(const SharedPtr<GraphViewModel>& model,
                              const GraphPinValuePlace& place,
                              const nodegraph::GraphPinValue& value,
                              nodegraph::GraphCommandList& list) noexcept;

    Allocator& allocator_;
    GraphInteractionOwner owner_ = nullptr;
    GraphPinValueFollowUp followUp_;
    // bracket을 연 모델이다.
    SharedPtr<GraphViewModel> open_;
};

} // namespace rocks::editor
