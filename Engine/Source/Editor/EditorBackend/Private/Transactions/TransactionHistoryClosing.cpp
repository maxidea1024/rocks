#include <EditorBackend/Transactions/TransactionHistory.h>

#include <Platform/Fatal.h>

// 기록부의 닫기 직전 통지다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.16절 1 — UE
// PreTransactionFinalized). End가 깊이 1인 Transaction을 확정하기 전에 구독자를 부른다.
namespace rocks::editor {

Result<void> TransactionHistory::AddClosingListener(TransactionClosingListener& listener) noexcept {
    for (TransactionClosingListener* existing : closingListeners_) {
        if (existing == &listener) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return closingListeners_.TryPushBack(&listener);
}

void TransactionHistory::RemoveClosingListener(TransactionClosingListener& listener) noexcept {
    for (usize index = 0; index < closingListeners_.Size(); ++index) {
        if (closingListeners_[index] != &listener) {
            continue;
        }

        // 통지 중이면 자리를 비워 두고 통지가 끝난 뒤 당긴다(그 뒤 콜백을 받지 않는다).
        if (closing_) {
            closingListeners_[index] = nullptr;
            closingRemoved_ = true;
        } else {
            (void)closingListeners_.TryRemoveAt(index, 1);
        }

        return;
    }
}

bool TransactionHistory::HasOpenEdit(ObjectHandle object) const noexcept {
    return depth_ > 0 && transactions_[transactions_.Size() - 1]->HasEdit(object);
}

void TransactionHistory::NotifyClosing(uint64 id) noexcept {
    // 통지 중 추가된 구독자는 다음 닫기부터다(지금 수까지만 돈다). 통지가 열고 닫지 않은 것을
    // 알아보려고 지금 상태를 둔다.
    const usize count = closingListeners_.Size();
    const usize editsBefore = openEditCount_;
    const bool preparingBefore = preparing_;
    const bool exclusiveBefore = exclusive_;
    closing_ = true;
    for (usize index = 0; index < count; ++index) {
        if (TransactionClosingListener* listener = closingListeners_[index]) {
            listener->OnTransactionClosing(*this, id);
        }
    }

    closing_ = false;
    if (closingRemoved_) {
        closingRemoved_ = false;
        usize kept = 0;
        for (usize index = 0; index < closingListeners_.Size(); ++index) {
            if (closingListeners_[index] != nullptr) {
                closingListeners_[kept++] = closingListeners_[index];
            }
        }

        if (kept < closingListeners_.Size()) {
            (void)closingListeners_.TryRemoveAt(kept, closingListeners_.Size() - kept);
        }
    }

    // 통지 안에서 연 중첩 Transaction은 통지 안에서 닫아야 한다(남기면 이 닫기가 확정할 수 없다).
    if (depth_ != 1 || openId_ != id) {
        platform::Fatal("A transaction closing listener left a nested transaction open");
    }

    // 통지가 연 Interactive 편집·준비 구간·배타 상호작용도 닫고 돌아와야 한다(남기면 확정 뒤 기록
    // 없는 쓰기나 영구 Busy가 된다 — 40.16절 1).
    if (openEditCount_ > editsBefore || (preparing_ && !preparingBefore) ||
        (exclusive_ && !exclusiveBefore)) {
        platform::Fatal(
            "A transaction closing listener left an edit, a spawn prepare section or an "
            "exclusive interaction open");
    }
}

} // namespace rocks::editor
