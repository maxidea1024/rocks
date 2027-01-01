#pragma once

#include <Base/Types.h>
#include <Core/Containers/Span.h>
#include <Core/Text/StringView.h>
#include <Object/AssetId.h>
#include <Object/ObjectHandle.h>

namespace rocks::editor {

// Transaction 기록부 상태 변화의 종류다(UE ETransactionStateEventType·UndoBufferChangedDelegate
// 대응 — Docs/Design/RocksStrata/15-Transactions.ko.md 15.2절).
enum class TransactionEventKind : uint8 {
    // 새 Transaction을 열었다(중첩 깊이 0 → 1).
    Started,
    // 확정된 기록이 있는 Transaction을 닫았다.
    Finalized,
    // Transaction을 취소했거나(Cancel — 기록을 되돌렸다) 확정된 기록 없이 닫아 버렸다(End).
    Canceled,
    // undo·redo를 적용했다(뒤에 HistoryChanged가 온다).
    UndoApplied,
    RedoApplied,
    // undo·redo 목록이 바뀌었다(Finalized·Canceled·적용·Reset 뒤 — 메뉴·기록 패널 갱신).
    HistoryChanged,
    // 열린 Transaction에 내용 구조 단계(StructuralStep::ChangesContent)를 기록했다 — World가 이미
    // 바뀌었다(Docs/Design/RocksStrata/18-SelectionAndCommands/ 18.7절, 문서 revision).
    StepRecorded,
    // 열린 Transaction 없이 구조 진입점이 World를 바꿨거나(기록 없음 — TransactionHistory::
    // NoteUnrecorded), 임포트가 열린 에셋의 내용을 바꿨다(NoteReplaced).
    Unrecorded
};

// 상태 통지 하나다. title·revived·removed는 통지 동안만 유효하다(HistoryChanged·Reset은 비어
// 있다). revived·removed는 그 적용(UndoApplied·RedoApplied·Canceled, Cancel이 Transaction을 남긴
// Finalized)에서 구조 단계가 되살린·없앤 객체
// handle이다(Docs/Design/RocksStrata/17-StructuralChanges .ko.md 17.11절 c2 — 되살린 객체는 변경
// 통지 구독이 없으므로 Inspector·Outliner가 다시 구독한다).
struct TransactionEvent {
    TransactionEventKind kind = TransactionEventKind::HistoryChanged;
    uint64 id = 0;
    StringView title{};
    Span<const ObjectHandle> revived{};
    Span<const ObjectHandle> removed{};
    // 문서 내용이 바뀌었다(18.7절): StepRecorded·Unrecorded는 늘 참, UndoApplied·RedoApplied·
    // Canceled(그리고 Cancel이 Transaction을 남긴 Finalized)는 그 적용이 객체 값을 썼거나 내용 구조
    // 단계가 바꾼 것이 있을 때 참이다. 선택만 바꾼 적용과 그 밖의 종류는 거짓이다.
    bool contentChanged = false;
    // 그 기록·적용이 닿은 추적 패키지다(Docs/Design/RocksStrata/19-EditDocuments.ko.md 19.3절 —
    // 기록부를 나눠 쓰는 문서가 자기 패키지일 때만 revision을 올린다). StepRecorded·적용 통지·
    // Finalized는 그 Transaction의 패키지 기록 전체(Finalized는 40-PeerRequests 40.19절 2 — 에셋
    // 변경 알림), Unrecorded는 그 변경의 패키지다. 비어 있으면 모른다(추적기
    // 없음·복사 실패 — 모든 문서가 자기 것으로 본다).
    Span<const AssetId> packages{};
};

// 기록부 상태 구독자다(Strata Edit 메뉴·undo 기록 패널). 소유 스레드에서 불린다. 발행 중 추가는
// 다음 발행부터, 제거는 즉시다(EditObservers와 같은 규칙). 콜백 안에서 기록부 연산은 적용 중이면
// Busy다(15.7절).
//
// 사용 예:
//   class UndoMenu final : public TransactionListener {
//       void OnTransactionEvent(const TransactionEvent& event) noexcept override { Refresh(); }
//   };
//   (void)history.AddListener(menu);
class TransactionListener {
public:
    virtual void OnTransactionEvent(const TransactionEvent& event) noexcept = 0;

protected:
    ~TransactionListener() = default;
};

} // namespace rocks::editor
