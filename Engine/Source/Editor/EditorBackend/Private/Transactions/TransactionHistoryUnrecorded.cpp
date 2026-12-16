#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Platform/Fatal.h>

// 기록 없는 편집 구간이다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.17절 2 — 지형 TNR18).
namespace rocks::editor {

UnrecordedEditScope::UnrecordedEditScope(UnrecordedEditScope&& other) noexcept
    : history_(other.history_) {
    other.history_ = nullptr;
}

UnrecordedEditScope& UnrecordedEditScope::operator=(UnrecordedEditScope&& other) noexcept {
    if (this != &other) {
        Reset();
        history_ = other.history_;
        other.history_ = nullptr;
    }

    return *this;
}

UnrecordedEditScope::~UnrecordedEditScope() noexcept {
    Reset();
}

void UnrecordedEditScope::Reset() noexcept {
    if (history_ != nullptr) {
        TransactionHistory* history = history_;
        history_ = nullptr;
        history->EndUnrecorded();
    }
}

Result<UnrecordedEditScope> TransactionHistory::BeginUnrecorded() noexcept {
    // 열린 편집(Before와 After 사이)은 Transaction 없는 편집도 그 편집의 끝을 기다린다.
    if (depth_ > 0 || Reentered() || registry_.IsApplyingUndo() || preparing_ || replacing_ ||
        unrecorded_ || openEditCount_ > 0) {
        return Result<UnrecordedEditScope>::Failure(ErrorCode::Busy);
    }

    unrecorded_ = true;
    unrecordedTouched_ = false;
    return Result<UnrecordedEditScope>::Success(UnrecordedEditScope(*this));
}

void TransactionHistory::EndUnrecorded() noexcept {
    if (!unrecorded_) {
        platform::Fatal("An unrecorded edit scope was closed but never opened");
    }

    unrecorded_ = false;
    const bool touched = unrecordedTouched_;
    unrecordedTouched_ = false;
    if (touched) {
        NoteUnrecorded();
    }

    // 구간 동안 미룬 비우기 요청을 다시 본다(쉬지 않으면 다음 기회).
    ResetIfRequested();
}

} // namespace rocks::editor
