#include <EditorBackend/Transactions/Transaction.h>

namespace rocks::editor {

Transaction::Transaction(Allocator& allocator, uint64 id) noexcept
    : allocator_(allocator), id_(id), title_(allocator), context_(allocator), targets_(allocator) {
}

usize Transaction::BoxCount() const noexcept {
    usize count = 0;
    for (const UniquePtr<TransactionTarget>& target : targets_) {
        count += target->fields.Size();
    }

    return count;
}

usize Transaction::ConfirmedCount() const noexcept {
    usize count = 0;
    for (const UniquePtr<TransactionTarget>& target : targets_) {
        for (const TransactionField& field : target->fields) {
            count += field.confirmed ? 1 : 0;
        }
    }

    return count;
}

} // namespace rocks::editor
