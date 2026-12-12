#pragma once

#include <Core/Memory/Allocator.h>
#include <EditorBackend/Commands/CommandTypes.h>
#include <EditorBackend/Documents/EditDocuments.h>
#include <EditorBackend/GraphEditing/GraphEditing.h>
#include <NodeGraph/GraphCommand.h>

namespace rocks::editor {

// 그래프 편집 명령이다(Docs/Design/NodeGraph 8.7절 — 화면과 자동화가 같은 함수를 부른다). 대상은
// header.document(에셋 문서) 패키지의 object 세션이다(GraphEditing::Open으로 먼저 연다). 적용한
// patch는 구조 단계 하나로 기록부에 들어가고, undo·redo는 EditCommands::Undo·Redo가 값 단계와 함께
// 한다.
//
// 결과(18.5절): 명령 검증 실패는 Rejected·DocumentRule(targetIndex = 실패한 명령 번호, error =
// mutator 오류, 자세한 사유는 failure), 세션 없음 InvalidTarget(0), 세션 고장 DocumentRule·
// DependencyFailed, 인코딩 고정 중 Busy, 적용 뒤 실패(할당 등) Failed다. 소유 스레드 전용이다.
//
// 배타 bracket(node drag·기본값 slider): BeginInteraction → UpdateInteraction 여러 번 →
// CommitInteraction(undo 하나) 또는 CancelInteraction(되돌림). bracket 동안 같은 기록부의 다른
// 명령·저장·닫기는 Busy다. Update 결과 revision은 그대로이고 Commit 때 한 번 오른다.
//
// 수명: graphs·documents보다 먼저 부순다. 열린 bracket이 남은 채 부수면 Fatal이다(셸은 문서 닫기
// 전에 CancelDocumentInteractions를 부른다).
//
// 사용 예(노드 추가):
//   CommandHeader header;
//   header.document = document.Id();
//   header.expectedRevision = document.Revision();
//   nodegraph::GraphCommandList list(allocator);
//   ... list에 AddNode를 넣는다 ...
//   auto done = commands.Execute(header, material, list, "Add Node");
class ROCKS_EDITORBACKEND_API GraphCommands {
public:
    explicit GraphCommands(GraphEditing& graphs) noexcept;
    ~GraphCommands();

    GraphCommands(const GraphCommands&) = delete;
    GraphCommands& operator=(const GraphCommands&) = delete;

    // 명령 목록 하나를 적용하고 기록한다(범위 이름 title, 비우면 "Edit Graph").
    // header.transactionId가 바깥 범위면 그 안에 중첩된다. 빈 patch(바꾼 것 없음)는 기록하지
    // 않는다.
    CommandResult Execute(const CommandHeader& header, ObjectHandle object,
                          const nodegraph::GraphCommandList& commands, StringView title = {},
                          nodegraph::GraphCommandFailure* failure = nullptr) noexcept;

    // 배타 bracket을 연다(범위 이름 title, 비우면 "Edit Graph"). 결과의 transactionId를 이후 호출
    // 머리에 싣는다.
    CommandResult BeginInteraction(const CommandHeader& header, ObjectHandle object,
                                   StringView title = {}) noexcept;

    // 열린 bracket에 명령 목록을 적용한다(즉시 반영, interactive 통지). 머리의 문서·transactionId가
    // 열린 bracket의 것이 아니면 TransactionMismatch다. 검증 실패면 bracket은 열린 채 남는다.
    CommandResult UpdateInteraction(const CommandHeader& header,
                                    const nodegraph::GraphCommandList& commands,
                                    nodegraph::GraphCommandFailure* failure = nullptr) noexcept;

    // bracket을 닫아 합친 patch를 기록하고 범위를 닫는다. 기록 자리를 먼저 잡고, 못 잡으면
    // bracket을 연 채 Failed다.
    CommandResult CommitInteraction(const CommandHeader& header) noexcept;

    // bracket을 취소해 되돌리고 범위를 닫는다(바깥 묶음은 그대로 — End로 닫는다). 통지 할당이
    // 실패하면 bracket을 연 채 Failed다.
    CommandResult CancelInteraction(const CommandHeader& header) noexcept;

    // document의 열린 bracket을 취소한다(셸의 문서 닫기 흐름 — EditCommands::CancelDocumentDrags와
    // 함께). 취소한 수(0 또는 1)다. 오류: 취소 실패(그 오류 — bracket은 열려 있다).
    Result<usize> CancelDocumentInteractions(DocumentId document) noexcept;

    // 열린 bracket이 있는지다.
    bool InteractionOpen() const noexcept {
        return bracketSession_ != nullptr;
    }

    // 열린 bracket의 transaction id다(없으면 0). bracket을 연 쪽이 자기 bracket이 아직 열려 있는지
    // 비교한다(밖에서 취소된 빈 bracket은 통지가 없다).
    uint64 InteractionTransaction() const noexcept {
        return bracketSession_ != nullptr ? bracketTransaction_ : 0;
    }

private:
    // 18.6절 1–4단계와 문서 종류·세션·고장 검사다. 통과하면 document·session을 둔다.
    bool CheckSession(const CommandHeader& header, ObjectHandle object, EditDocument*& document,
                      GraphEditSession*& session, CommandResult& result) noexcept;
    // 열린 bracket의 머리인지다(1–4단계 — 배타 표지는 빼고 본다).
    bool CheckBracket(const CommandHeader& header, EditDocument*& document,
                      CommandResult& result) noexcept;
    // bracket을 취소하고 범위를 닫는다.
    Result<void> CancelOpen() noexcept;
    // bracket 상태를 지운다(표지·끌기 수 내리기).
    void ClearBracket() noexcept;

    // 기록하지 못한 patch를 되돌린다(문서를 명령 전으로 — 실패는 Error 로그).
    static void RevertUnrecorded(GraphEditSession& session, nodegraph::GraphPatch& patch,
                                 ErrorCode cause) noexcept;
    // patch를 구조 단계 하나로 기록하고 그래프 필드 override를 남긴다(자리는 호출자가 확보했다).
    // 실패하면 patch를 되돌리고 오류다.
    static Result<void> RecordPatch(TransactionHistory& history, GraphEditSession& session,
                                    nodegraph::GraphPatch& patch) noexcept;

    GraphEditing& graphs_;
    // 열린 bracket이다(없으면 null).
    GraphEditSession* bracketSession_ = nullptr;
    EditDocument* bracketDocument_ = nullptr;
    DocumentId bracketDocumentId_{};
    uint64 bracketTransaction_ = 0;
};

} // namespace rocks::editor
