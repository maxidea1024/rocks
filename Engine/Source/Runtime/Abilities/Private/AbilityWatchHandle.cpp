#include "AbilityWatchFlag.h"

#include <Abilities/AbilityWatchHandle.h>

namespace rocks {

AbilityWatchHandle::~AbilityWatchHandle() {
    Reset();
}

AbilityWatchHandle::AbilityWatchHandle(AbilityWatchHandle&& other) noexcept
    : flag_(Move(other.flag_)) {
}

AbilityWatchHandle& AbilityWatchHandle::operator=(AbilityWatchHandle&& other) noexcept {
    if (this != &other) {
        Reset();
        flag_ = Move(other.flag_);
    }

    return *this;
}

bool AbilityWatchHandle::IsValid() const noexcept {
    const SharedPtr<detail::AbilityWatchFlag> flag = flag_.Lock();
    return flag && flag->active;
}

void AbilityWatchHandle::Reset() noexcept {
    if (const SharedPtr<detail::AbilityWatchFlag> flag = flag_.Lock()) {
        flag->active = false;
    }

    flag_.Reset();
}

} // namespace rocks
