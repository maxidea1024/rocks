#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/TransactionToken.h>

#include <Core/Diagnostics/Log.h>

namespace rocks::editor {

TransactionToken::TransactionToken(TransactionToken&& other) noexcept
    : history_(other.history_), id_(other.id_) {
    other.history_ = nullptr;
    other.id_ = 0;
}

TransactionToken& TransactionToken::operator=(TransactionToken&& other) noexcept {
    if (this != &other) {
        Close();
        history_ = other.history_;
        id_ = other.id_;
        other.history_ = nullptr;
        other.id_ = 0;
    }

    return *this;
}

TransactionToken::~TransactionToken() noexcept {
    Close();
}

void TransactionToken::Close() noexcept {
    if (history_ == nullptr) {
        return;
    }

    // drag가 끝을 놓쳐도 기록은 남긴다(15.3절 5) — 경로가 비정상이라 알린다.
    Log::Warning(LogEditorBackend, "Transaction token {Id} was destroyed while open; ending it",
                 id_);
    TransactionHistory* history = history_;
    history_ = nullptr;
    if (auto ended = history->End(id_); !ended) {
        Log::Error(LogEditorBackend, "Transaction {Id} could not end with its token ({Error})", id_,
                   ErrorCodeName(ended.Error()));
    }
}

Result<void> TransactionToken::End() noexcept {
    if (history_ == nullptr) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    TransactionHistory* history = history_;
    history_ = nullptr;
    return history->End(id_);
}

Result<TransactionOutcome> TransactionToken::Cancel() noexcept {
    if (history_ == nullptr) {
        return Result<TransactionOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    auto canceled = history_->Cancel(id_);
    if (canceled) {
        history_ = nullptr;
    }

    return canceled;
}

} // namespace rocks::editor
