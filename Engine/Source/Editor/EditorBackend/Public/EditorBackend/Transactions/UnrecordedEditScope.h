#pragma once

#include <Base/Types.h>

namespace rocks::editor {

class TransactionHistory;

// 기록 없는 편집 구간이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.17절 2 — 지형 TNR18,
// UE에서 Transaction 밖 병합 쓰기). TransactionHistory::BeginUnrecorded가 주고, 놓으면(Reset·소멸)
// 닫는다. 열린 동안 Transaction 밖 값 편집·구조 진입은 "outside a transaction" Warning 없이
// 패키지만 dirty로 두고, 그 안의 NoteUnrecorded는 미뤘다가 닫을 때 바뀐 것이 있으면 Unrecorded 통지
// 하나로 낸다. 구간 안의 Begin·Undo·Redo·Reset은 Busy다. 구간 안에서 연 Interactive 편집은 닫기
// 전에 끝낸다(남으면 닫을 때 Fatal). undo·redo 목록은 그대로다. 옮길 수 있고 복사할 수 없다.
//
// 사용 예(지형 병합 처리 — UndoApplied 구독자 안):
//   auto scope = history.BeginUnrecorded();
//   if (!scope) {
//       return;   // 열린 Transaction 등 — 다음 기회에
//   }
//   ... EditObjects(origin Propagation)로 병합 결과 쓰기 ...
//   scope.Value().Reset();   // 또는 범위를 벗어나며 닫힘
//
// 수명: 기록부보다 먼저 놓는다(열린 채 기록부가 끝나면 Fatal). 소유 스레드(게임 스레드)에서만
// 쓴다.
class ROCKS_EDITORBACKEND_API UnrecordedEditScope {
public:
    UnrecordedEditScope() noexcept = default;
    UnrecordedEditScope(UnrecordedEditScope&& other) noexcept;
    UnrecordedEditScope& operator=(UnrecordedEditScope&& other) noexcept;
    UnrecordedEditScope(const UnrecordedEditScope&) = delete;
    UnrecordedEditScope& operator=(const UnrecordedEditScope&) = delete;
    ~UnrecordedEditScope() noexcept;

    // 구간을 쥐고 있는지다.
    bool IsOpen() const noexcept {
        return history_ != nullptr;
    }

    // 구간을 닫는다(여러 번 불러도 된다).
    void Reset() noexcept;

private:
    friend class TransactionHistory;

    explicit UnrecordedEditScope(TransactionHistory& history) noexcept : history_(&history) {
    }

    TransactionHistory* history_ = nullptr;
};

} // namespace rocks::editor
