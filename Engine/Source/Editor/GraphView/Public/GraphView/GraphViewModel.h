#pragma once

#include <Core/Containers/Array.h>
#include <Core/Memory/Allocator.h>
#include <Core/Memory/SharedPtr.h>
#include <GraphView/GraphEditResult.h>
#include <GraphView/GraphViewModelListener.h>
#include <GraphView/GraphViewRead.h>
#include <Localization/Text.h>
#include <NodeGraph/GraphIdSource.h>

namespace rocks::editor {

// 모델 bracket의 소유자 표지다(11.4.8절 GD-V70 — 비교만 하고 가리키는 것을 쓰지 않는다).
using GraphInteractionOwner = const void*;

// 그래프 화면이 문서를 읽고 바꾸는 유일한 길이다(Docs/Design/NodeGraph 11.4절 GD-V1). 에디터 문서는
// GraphSessionModel(EditorBackend 세션·기록부), 갤러리·시험·문서 없는 도구는 GraphMutatorModel(독립
// mutator와 자체 undo 목록)이다. 화면(GraphCanvas)이 SharedPtr로 쥔다. 소유 스레드(UI 스레드)
// 전용이다.
//
// 변경 호출(Execute·bracket 넷·Undo·Redo)은 통지 콜백 안에서 Busy다(콜백 안 명령의 patch가 바깥
// patch보다 먼저 쌓이면 LIFO가 깨진다 — 8.7절 세션 규칙과 같다). 제목은 Text다(기록부 제목은 그
// 자리에서 원문 문맥으로 푼 문구).
//
// bracket(노드 drag·기본값 slider): BeginInteraction → UpdateInteraction 여러 번 →
// CommitInteraction(undo 하나) 또는 CancelInteraction(되돌림). 모델은 bracket 하나를 소유자와 함께
// 쥔다. InteractionOwner는 저장한 상태만 믿지 않는다 — 밖에서(셸 CancelDocumentInteractions)
// 취소되면 null이다.
//
// 수명: SharedPtr로 만든다(각 모델의 TryMake). 통지 콜백 안에서 마지막 참조를 놓아도 되게 변경
// 호출과 통지 동안 자기 참조를 쥔다 — 호출이 끝난 뒤 부서진다.
//
// 사용 예(노드 drag):
//   if (model.IsReadOnly()) { return; }
//   if (!model.BeginInteraction(Loc("GraphView.Move", "Move Node"), this).IsSuccess()) { return; }
//   model.UpdateInteraction(this, moveList);   // 끄는 동안 여러 번
//   model.CommitInteraction(this);             // 놓으면 undo 하나
class ROCKS_GRAPHVIEW_API GraphViewModel : public EnableSharedFromThis<GraphViewModel> {
public:
    virtual ~GraphViewModel() noexcept;

    GraphViewModel(const GraphViewModel&) = delete;
    GraphViewModel& operator=(const GraphViewModel&) = delete;

    // 읽기 잡기다. 오류: 닫힌 모델 NotFound, 세션 객체 조회 오류(StaleHandle·WrongThread 등).
    virtual Result<GraphViewRead> Read() noexcept = 0;

    // 명령 목록 하나를 적용하고 undo 하나로 기록한다(빈 patch는 기록하지 않는다). 열린 bracket이
    // 있으면 Busy다.
    virtual GraphEditResult Execute(const nodegraph::GraphCommandList& commands,
                                    const Text& title) noexcept = 0;

    // bracket을 owner 소유로 연다(Docs/Design/NodeGraph 11.4.8절 GD-V70 — 모델에 하나, 캔버스가
    // 자기 this를 준다). 이미 열려 있으면(누구 것이든) Busy, owner가 null이면 InvalidArgument다.
    //
    // 사용 예(노드 drag):
    //   if (!model->BeginInteraction(title, this).IsSuccess()) { return; }
    //   (void)model->UpdateInteraction(this, moves);
    //   (void)model->CommitInteraction(this);
    virtual GraphEditResult BeginInteraction(const Text& title,
                                             GraphInteractionOwner owner) noexcept = 0;
    // 열린 bracket에 명령 목록을 적용한다(즉시 반영 — 검증 실패면 bracket은 열린 채 남는다). 열린
    // bracket이 없거나 owner의 것이 아니면 TransactionMismatch다(상태 그대로).
    virtual GraphEditResult
    UpdateInteraction(GraphInteractionOwner owner,
                      const nodegraph::GraphCommandList& commands) noexcept = 0;
    // owner의 bracket을 닫아 합친 변경을 undo 하나로 기록한다(남의 것이면 TransactionMismatch).
    virtual GraphEditResult CommitInteraction(GraphInteractionOwner owner) noexcept = 0;
    // owner의 bracket을 취소해 되돌린다(남의 것이면 TransactionMismatch).
    virtual GraphEditResult CancelInteraction(GraphInteractionOwner owner) noexcept = 0;
    // 열린 bracket의 소유자다(없으면 null — 밖에서 취소됐으면 null).
    virtual GraphInteractionOwner InteractionOwner() const noexcept = 0;

    virtual GraphEditResult Undo() noexcept = 0;
    virtual GraphEditResult Redo() noexcept = 0;
    virtual bool CanUndo() const noexcept = 0;
    virtual bool CanRedo() const noexcept = 0;

    // 문서를 바꿀 수 없는지다: 문서 읽기 전용, 세션·mutator 고장, 닫힌 모델. 변경 통지가 없으므로
    // 화면은 몸짓을 시작할 때마다 묻는다.
    virtual bool IsReadOnly() const noexcept = 0;

    // 새 노드·edge id를 내는 공급자다(노드 생성 메뉴의 AddNode — 11.4.7절 NG5e1). 문서의 mutator가
    // 쓰는 것과 같은 공급자라 시험·template의 결정적 id가 메뉴에서도 이어진다. 닫힌 모델은
    // null이다. 반환 참조는 다음 변경 호출·닫힘 전까지만 쓴다.
    virtual nodegraph::GraphIdSource* Ids() noexcept = 0;

    // 통지 구독이다. 발행 중 추가는 다음 발행부터, 제거는 즉시다. 오류: 이미 있음 AlreadyExists,
    // 할당 실패 OutOfMemory.
    Result<void> AddListener(GraphViewModelListener& listener) noexcept;
    void RemoveListener(GraphViewModelListener& listener) noexcept;

    // 통지를 옮기는 중(콜백 안)인지다.
    bool Notifying() const noexcept {
        return notifying_ > 0;
    }

protected:
    explicit GraphViewModel(Allocator& allocator) noexcept;

    // 구독자에게 묶음을 옮긴다(own — 이 모델의 호출이 낸 묶음).
    void NotifyChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept;
    // 구독자에게 닫힘을 알린다.
    void NotifyClosed() noexcept;

    // 통지 콜백 안의 변경 호출 거부다(Rejected·Busy).
    static GraphEditResult BusyResult() noexcept;
    static GraphEditResult RejectedResult(CommandIssue issue,
                                          ErrorCode error = ErrorCode::None) noexcept;
    static GraphEditResult FailedResult(ErrorCode error) noexcept;

    // 이 모델의 호출 중 온 묶음이 그 호출의 것인지다. 등록표 반영·다시 읽기는 호출 중에 와도
    // 미뤄 둔 바깥 변경이므로 own이 아니다.
    static bool OwnBatch(const nodegraph::GraphChangeBatch& batch, bool applying) noexcept;

    // 호출·통지 동안 자기 참조를 쥔다(콜백 안 마지막 참조 해제 대비). 소멸 중·SharedPtr 밖에서
    // 만든 객체는 빈 포인터다.
    SharedPtr<GraphViewModel> KeepAlive() noexcept {
        return SharedFromThis();
    }

    Allocator& allocator_;

private:
    void EndNotify() noexcept;

    Array<GraphViewModelListener*> listeners_;
    // 발행 중 깊이와 발행 중 뺀 구독자가 있었는지다(뺀 칸은 null — 발행이 끝나면 지운다).
    uint32 notifying_ = 0;
    bool removedWhileNotifying_ = false;
};

} // namespace rocks::editor
