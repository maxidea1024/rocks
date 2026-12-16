#pragma once

#include <EditorBackend/Transactions/TransactionHistory.h>

namespace rocks::editor {

// 기록부의 객체 교체 구간 범위다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 2 — 셸이
// Sparks reload를 적용하고 기록·선택을 새 객체에 다시 잇는 동안). 생성자가
// TransactionHistory::BeginObjectReplace, 소멸자가 EndObjectReplace다. 열지 못한 범위(기록부가
// 쉬지 않음 — Busy)는 아무것도 하지 않고 IsOpen이 거짓이며 Error()가 그 이유다 — 셸은 그 Tick의
// 적용을 건너뛴다. 이동·복사하지 않는다.
//
// 사용 예:
//   ObjectReplaceScope scope(history);
//   if (!scope.IsOpen()) {
//       return;   // 다음 Tick에 다시
//   }
//   ... ApplyPendingReload → RemapObjects → SelectionSet::Remap ...
class ROCKS_EDITORBACKEND_API ObjectReplaceScope {
public:
    explicit ObjectReplaceScope(TransactionHistory& history) noexcept;
    ~ObjectReplaceScope() noexcept;

    ObjectReplaceScope(const ObjectReplaceScope&) = delete;
    ObjectReplaceScope& operator=(const ObjectReplaceScope&) = delete;

    bool IsOpen() const noexcept {
        return error_ == ErrorCode::None;
    }

    // 열지 못한 이유다(열렸으면 None).
    ErrorCode Error() const noexcept {
        return error_;
    }

private:
    TransactionHistory& history_;
    ErrorCode error_ = ErrorCode::None;
};

} // namespace rocks::editor
