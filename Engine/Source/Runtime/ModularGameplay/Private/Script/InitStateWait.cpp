#include "InitStateWaitRecord.h"

namespace rocks {

InitStateWait::InitStateWait(Allocator& allocator) noexcept : finished(allocator) {
}

InitStateWait::~InitStateWait() noexcept = default;

void InitStateWait::Cancel() const noexcept {
    if (const SharedPtr<detail::InitStateWaitRecord> record = record_.Lock()) {
        record->watch.Reset();
    }
}

} // namespace rocks
