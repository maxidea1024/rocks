#include <EditorBackend/Transactions/Transaction.h>

namespace rocks::editor {

Transaction::Transaction(Allocator& allocator, uint64 id) noexcept
    : allocator_(allocator), id_(id), title_(allocator), context_(allocator), steps_(allocator),
      packages_(allocator), copies_(allocator) {
}

usize Transaction::TargetCount() const noexcept {
    usize count = 0;
    for (const UniquePtr<TransactionStep>& step : steps_) {
        count += step->targets.Size();
    }

    return count;
}

usize Transaction::SnapshotBytes() const noexcept {
    usize bytes = 0;
    for (const UniquePtr<TransactionStep>& step : steps_) {
        if (step->IsStructural()) {
            bytes += step->structural->SnapshotBytes();
        }
    }

    return bytes;
}

usize Transaction::BoxCount() const noexcept {
    usize count = 0;
    for (const UniquePtr<TransactionStep>& step : steps_) {
        if (step->IsStructural()) {
            count += step->structural->BoxCount();
            continue;
        }

        for (const UniquePtr<TransactionTarget>& target : step->targets) {
            for (const TransactionField& field : target->fields) {
                count += field.weight;
            }
        }
    }

    return count;
}

usize Transaction::ConfirmedCount() const noexcept {
    usize count = 0;
    for (const UniquePtr<TransactionStep>& step : steps_) {
        if (step->IsStructural()) {
            ++count;
            continue;
        }

        for (const UniquePtr<TransactionTarget>& target : step->targets) {
            for (const TransactionField& field : target->fields) {
                count += field.confirmed ? 1 : 0;
            }
        }
    }

    return count;
}

bool Transaction::HasEdit(ObjectHandle object) const noexcept {
    for (const UniquePtr<TransactionStep>& step : steps_) {
        for (const UniquePtr<TransactionTarget>& target : step->targets) {
            if (target->object != object) {
                continue;
            }

            for (const TransactionField& field : target->fields) {
                if (field.confirmed) {
                    return true;
                }
            }
        }
    }

    return false;
}

bool Transaction::HasStructural() const noexcept {
    for (const UniquePtr<TransactionStep>& step : steps_) {
        if (step->IsStructural() && step->structural->TouchesObjects()) {
            return true;
        }
    }

    return false;
}

} // namespace rocks::editor
