#pragma once

#include <EditorBackend/Transactions/TransactionHistory.h>

namespace rocks::editor::detail {

// 진입점이 확보한 기록 칸 하나다. 기록하지 못하고 끝나면 칸을 돌려놓는다(남은 칸이 다음 기록의
// 진입 검사를 건너뛰게 하지 않는다 — 17.11절 c2 재검토 하 2).
class ReservedRecord {
public:
    explicit ReservedRecord(TransactionHistory& history) noexcept : history_(history) {
    }

    ReservedRecord(const ReservedRecord&) = delete;
    ReservedRecord& operator=(const ReservedRecord&) = delete;

    ~ReservedRecord() {
        if (held_) {
            history_.CancelReservation(1);
        }
    }

    Result<void> Reserve() noexcept {
        auto reserved = history_.ReserveStructural();
        held_ = reserved.IsOk();
        return reserved;
    }

    Result<void> Record(UniquePtr<StructuralStep>& step) noexcept {
        auto recorded = history_.RecordStructural(step);
        held_ = held_ && !recorded;
        return recorded;
    }

private:
    TransactionHistory& history_;
    bool held_ = false;
};

} // namespace rocks::editor::detail
