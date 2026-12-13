#pragma once

#include <Core/Memory/SharedPtr.h>
#include <EditorBackend/Commands/EditCommands.h>
#include <EditorBackend/GraphEditing/GraphCommands.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <GraphView/GraphViewModel.h>

namespace rocks::editor {

// 에디터 문서의 그래프 화면 모델이다(Docs/Design/NodeGraph 11.4절 GD-V1). EditorBackend 그래프 세션
// 위에서 편집은 GraphCommands(기록부 Transaction — 값 편집과 같은 undo 목록), undo·redo는
// EditCommands::Undo·Redo(문서 공용 기록부)로 한다. 명령 머리 revision은 AnyRevision이다(GD-V12 —
// 몸짓 사이 다른 쓰기는 통지로 드러나 화면이 몸짓을 취소한다).
//
// 수명: 세션은 패키지 닫기·다시 열기·GraphEditing 소멸 때 사라진다. 모델은 GraphEditingListener::
// OnSessionClosing에서 세션 구독을 떼고 닫힌 상태(읽기 전용, Read NotFound)가 되며 OnModelClosed를
// 보낸다. 닫히지 않은 채 부수면 자기 열린 bracket을 취소하고(실패는 Error 로그) 구독을 뗀다.
// 닫히기 전에는 commands·edits가 모델보다 오래 산다(닫힌 뒤에는 먼저 사라져도 된다). 소유
// 스레드 전용이다.
//
// 사용 예(머티리얼 편집기):
//   auto session = graphs.Open(document.Id(), material, binding);
//   auto model = GraphSessionModel::TryMake(allocator, graphs, *session.Value(), graphCommands,
//                                           editCommands, document.Id());
//   canvas->SetModel(model.Value());
class ROCKS_GRAPHVIEW_API GraphSessionModel final : public GraphViewModel,
                                                    private GraphEditListener,
                                                    private GraphEditingListener {
public:
    // 모델을 만들고 세션·표를 구독한다. 오류: document가 없음 NotFound, session이 graphs의 세션이
    // 아니거나 document의 패키지 세션이 아님 InvalidArgument, 할당 실패 OutOfMemory.
    static Result<SharedPtr<GraphSessionModel>>
    TryMake(Allocator& allocator, GraphEditing& graphs, GraphEditSession& session,
            GraphCommands& commands, EditCommands& edits, DocumentId document) noexcept;

    // TryMake만 부른다(SharedPtr::TryMake가 공개 생성자를 요구한다).
    GraphSessionModel(Allocator& allocator, GraphEditing& graphs, GraphEditSession& session,
                      GraphCommands& commands, EditCommands& edits, DocumentId document) noexcept;
    ~GraphSessionModel() noexcept override;

    // 세션이 사라져 문서에서 떨어졌는지다.
    bool IsClosed() const noexcept {
        return session_ == nullptr;
    }

    DocumentId Document() const noexcept {
        return document_;
    }

    Result<GraphViewRead> Read() noexcept override;
    GraphEditResult Execute(const nodegraph::GraphCommandList& commands,
                            const Text& title) noexcept override;
    GraphEditResult BeginInteraction(const Text& title,
                                     GraphInteractionOwner owner) noexcept override;
    GraphEditResult
    UpdateInteraction(GraphInteractionOwner owner,
                      const nodegraph::GraphCommandList& commands) noexcept override;
    GraphEditResult CommitInteraction(GraphInteractionOwner owner) noexcept override;
    GraphEditResult CancelInteraction(GraphInteractionOwner owner) noexcept override;
    GraphInteractionOwner InteractionOwner() const noexcept override;
    GraphEditResult Undo() noexcept override;
    GraphEditResult Redo() noexcept override;
    bool CanUndo() const noexcept override;
    bool CanRedo() const noexcept override;
    bool IsReadOnly() const noexcept override;
    nodegraph::GraphIdSource* Ids() noexcept override;

private:
    Result<void> Start() noexcept;
    // 구독을 떼고 세션을 놓는다.
    void Detach() noexcept;

    // 변경 호출 앞 공통 검사다(통지 콜백 안 Busy, 닫힘 ReadOnly).
    bool CheckChange(GraphEditResult& result) const noexcept;
    // 새 변경(명령·bracket 시작·갱신·undo·redo) 앞 검사다 — CheckChange에 읽기 전용 거부를 더한다
    // (확정·취소는 읽기 전용이어도 자기 bracket을 닫을 수 있어야 한다).
    bool CheckStart(GraphEditResult& result) const noexcept;
    CommandHeader Header(uint64 transaction) noexcept;
    // 이 모델의 bracket이 세션에 아직 열려 있는지다(저장한 번호를 세션 상태와 대조한다).
    bool BracketOpen() const noexcept;
    // 닫히거나 밖에서 취소된 bracket을 잊는다(번호·소유자).
    void ForgetBracket() noexcept;

    void OnGraphEdited(const GraphEditSession& session,
                       const nodegraph::GraphChangeBatch& batch) noexcept override;
    void OnSessionClosing(GraphEditSession& session) noexcept override;

    GraphEditing* graphs_ = nullptr;
    GraphEditSession* session_ = nullptr;
    GraphCommands& commands_;
    EditCommands& edits_;
    DocumentId document_;
    // 이 모델의 bracket Transaction 번호다(0이면 없음).
    uint64 transaction_ = 0;
    // 그 bracket의 소유자다(11.4.8절 GD-V70).
    GraphInteractionOwner owner_ = nullptr;
    // 이 모델의 호출 깊이다(그동안 온 통지는 own).
    uint32 applying_ = 0;
    uint64 requests_ = 0;
};

} // namespace rocks::editor
