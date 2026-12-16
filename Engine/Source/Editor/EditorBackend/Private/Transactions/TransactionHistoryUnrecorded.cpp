#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Platform/Fatal.h>

// 기록부의 기록 없는 편집 구간 열기·닫기다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.17절 2
// — 지형 TNR18).
namespace rocks::editor {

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

    // 구간 안에서 연 편집(여는 조건이 열린 편집 0)이 남으면 뒤 쓰기가 구간 밖 기록 없는 쓰기가
    // 된다(40.17절 2, 개정 36).
    if (openEditCount_ > 0) {
        platform::Fatal("An interactive edit opened in an unrecorded edit scope was still open "
                        "when the scope closed");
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
