#include <EditorBackend/EditorBackendLog.h>
#include <EditorBackend/Transactions/TransactionScope.h>

#include <Core/Diagnostics/Log.h>
#include <Platform/Fatal.h>

namespace rocks::editor {

TransactionScope::TransactionScope(TransactionHistory& history, StringView title,
                                   StringView context) noexcept
    : history_(history) {
    auto begun = history_.Begin(title, context);
    if (!begun) {
        Log::Warning(LogEditorBackend, "Transaction '{Title}' could not begin ({Error})", title,
                     ErrorCodeName(begun.Error()));
        return;
    }

    id_ = begun.Value();
    open_ = true;
}

TransactionScope::~TransactionScope() noexcept {
    if (!open_) {
        return;
    }

    if (auto ended = history_.End(id_); !ended) {
        Log::Error(LogEditorBackend, "Transaction {Id} could not end with its scope ({Error})", id_,
                   ErrorCodeName(ended.Error()));
    }
}

Result<TransactionOutcome> TransactionScope::Cancel() noexcept {
    if (!open_) {
        return Result<TransactionOutcome>::Failure(ErrorCode::InvalidArgument);
    }

    auto canceled = history_.Cancel(id_);
    if (canceled) {
        open_ = false;
    }

    return canceled;
}

void TransactionScope::Abandon() noexcept {
    if (open_ && history_.OpenId() == id_) {
        platform::Fatal("A transaction scope was abandoned while its transaction is still open");
    }

    open_ = false;
}

} // namespace rocks::editor
