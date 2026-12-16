#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Platform/Fatal.h>

// 기록부의 객체 교체 구간이다(Docs/Design/RocksStrata/15-Transactions.ko.md 15.13절 2 — Sparks
// reload 적용과 기록 다시 잇기 사이에 기록부를 쓰지 않게 막는다).
namespace rocks::editor {

Result<void> TransactionHistory::BeginObjectReplace() noexcept {
    // 열린 편집(Before와 After 사이 — Transaction 없는 편집 포함)이 옛 객체를 쥐고 있을 수 있다.
    if (replacing_ || openEditCount_ > 0) {
        return Result<void>::Failure(ErrorCode::Busy);
    }

    if (auto idle = CheckIdle(); !idle) {
        return idle;
    }

    replacing_ = true;
    replaceChanged_ = false;
    replaceSawApply_ = false;
    return Result<void>::Success();
}

void TransactionHistory::EndObjectReplace() noexcept {
    if (!replacing_) {
        platform::Fatal("A transaction history object replace section was closed but never opened");
    }

    replacing_ = false;
    const bool changed = replaceChanged_ || replaceSawApply_;
    replaceChanged_ = false;
    replaceSawApply_ = false;
    // 예약된 비우기가 되면 그 통지(HistoryChanged)가 나가므로 겹쳐 내지 않는다.
    if (resetRequested_) {
        ResetIfRequested();
        if (!resetRequested_) {
            return;
        }
    }

    if (changed) {
        Emit(TransactionEventKind::HistoryChanged, 0, {});
    }
}

} // namespace rocks::editor
