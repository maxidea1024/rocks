#include "AbilityWaitBoard.h"
#include "AbilityWaitRecord.h"

#include <Base/InitializerList.h>
#include <Core/Move.h>

namespace rocks::detail {

AbilityWaitBoard::AbilityWaitBoard(Allocator& allocator) noexcept
    : posted_(allocator), sending_(allocator), sent_(allocator) {
}

Result<void> AbilityWaitBoard::Reserve() noexcept {
    if (closed_) {
        return Result<void>::Failure(ErrorCode::NotReady);
    }

    for (Records* const records : {&posted_, &sending_, &sent_}) {
        if (auto reserved = records->TryEnsureCapacity(live_ + 1); !reserved) {
            return reserved;
        }
    }

    ++live_;
    return Result<void>::Success();
}

void AbilityWaitBoard::Release() noexcept {
    --live_;
}

void AbilityWaitBoard::Post(const SharedPtr<AbilityWaitRecord>& record) noexcept {
    if (closed_ || record->posted) {
        return;
    }

    record->posted = true;
    (void)posted_.TryPushBack(SharedPtr<AbilityWaitRecord>(record));
}

void AbilityWaitBoard::Send() noexcept {
    // 끝을 들은 스크립트의 단계가 지났다.
    sent_.Clear();
    Records empty = Move(sending_);
    sending_ = Move(posted_);
    posted_ = Move(empty);
    // 듣는 C++가 World를 끝내면 목록이 빈다.
    for (usize index = 0; index < sending_.Size(); ++index) {
        const SharedPtr<AbilityWaitRecord> record = sending_[index];
        record->posted = false;
        const bool isOver = record->finished;
        record->Tell(isOver);
        if (isOver && !closed_) {
            (void)sent_.TryPushBack(SharedPtr<AbilityWaitRecord>(record));
        }
    }

    sending_.Clear();
}

void AbilityWaitBoard::Close() noexcept {
    closed_ = true;
    posted_.Clear();
    sending_.Clear();
    sent_.Clear();
}

} // namespace rocks::detail
