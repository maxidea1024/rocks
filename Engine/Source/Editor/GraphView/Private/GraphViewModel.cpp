#include <GraphView/GraphViewModel.h>

namespace rocks::editor {

GraphViewModel::GraphViewModel(Allocator& allocator) noexcept
    : allocator_(allocator), listeners_(allocator) {
}

GraphViewModel::~GraphViewModel() noexcept = default;

Result<void> GraphViewModel::AddListener(GraphViewModelListener& listener) noexcept {
    for (GraphViewModelListener* existing : listeners_) {
        if (existing == &listener) {
            return Result<void>::Failure(ErrorCode::AlreadyExists);
        }
    }

    return listeners_.TryPushBack(&listener);
}

void GraphViewModel::RemoveListener(GraphViewModelListener& listener) noexcept {
    for (usize index = 0; index < listeners_.Size(); ++index) {
        if (listeners_[index] != &listener) {
            continue;
        }

        if (notifying_ > 0) {
            listeners_[index] = nullptr;
            removedWhileNotifying_ = true;
        } else {
            (void)listeners_.TryRemoveAt(index, 1);
        }

        return;
    }
}

void GraphViewModel::NotifyChanged(const nodegraph::GraphChangeBatch& batch, bool own) noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    ++notifying_;
    // 발행 중 추가된 구독자는 다음 발행부터다(지금 수까지만 돈다).
    const usize count = listeners_.Size();
    for (usize index = 0; index < count; ++index) {
        if (listeners_[index] != nullptr) {
            listeners_[index]->OnModelChanged(batch, own);
        }
    }

    EndNotify();
}

void GraphViewModel::NotifyClosed() noexcept {
    const SharedPtr<GraphViewModel> keepAlive = KeepAlive();
    ++notifying_;
    const usize count = listeners_.Size();
    for (usize index = 0; index < count; ++index) {
        if (listeners_[index] != nullptr) {
            listeners_[index]->OnModelClosed();
        }
    }

    EndNotify();
}

void GraphViewModel::EndNotify() noexcept {
    --notifying_;
    if (notifying_ > 0 || !removedWhileNotifying_) {
        return;
    }

    removedWhileNotifying_ = false;
    for (usize index = listeners_.Size(); index > 0; --index) {
        if (listeners_[index - 1] == nullptr) {
            (void)listeners_.TryRemoveAt(index - 1, 1);
        }
    }
}

bool GraphViewModel::OwnBatch(const nodegraph::GraphChangeBatch& batch, bool applying) noexcept {
    return applying && batch.cause != nodegraph::GraphChangeCause::Registry &&
           batch.cause != nodegraph::GraphChangeCause::Reload;
}

GraphEditResult GraphViewModel::BusyResult() noexcept {
    return RejectedResult(CommandIssue::Busy, ErrorCode::Busy);
}

GraphEditResult GraphViewModel::RejectedResult(CommandIssue issue, ErrorCode error) noexcept {
    GraphEditResult result;
    result.status = CommandStatus::Rejected;
    result.issue = issue;
    result.error = error;
    return result;
}

GraphEditResult GraphViewModel::FailedResult(ErrorCode error) noexcept {
    GraphEditResult result;
    result.status = CommandStatus::Failed;
    result.error = error;
    return result;
}

} // namespace rocks::editor
