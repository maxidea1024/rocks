#include <EditorBackend/Transactions/TransactionHistory.h>
#include <EditorBackend/Transactions/UnrecordedEditScope.h>

// 기록 없는 편집 구간 객체다(Docs/Design/RocksStrata/40-PeerRequests.ko.md 40.17절 2).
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

} // namespace rocks::editor
