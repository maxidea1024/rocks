#include <ControlRig/RigNameBudget.h>
#include <Core/Text/NamePool.h>

namespace rocks {

Result<Name> RigNameBudget::FindOrMake(NamePool& names, StringView text,
                                       uint32& remaining) noexcept {
    // 거의 늘 이미 있다. 그때는 이 잠금을 지나지 않는다.
    auto found = names.TryFind(text);
    if (found || found.Error() != ErrorCode::NotFound) {
        return found;
    }

    const platform::LockGuard lock(mutex_);
    // 기다리는 동안 다른 스레드가 만들었을 수 있다.
    found = names.TryFind(text);
    if (found || found.Error() != ErrorCode::NotFound) {
        return found;
    }

    if (remaining == 0 || count_ >= limit_) {
        return Result<Name>::Failure(ErrorCode::CapacityExceeded);
    }

    auto made = names.TryIntern(text);
    if (made) {
        ++count_;
        --remaining;
    }

    return made;
}

uint32 RigNameBudget::Count() const noexcept {
    const platform::LockGuard lock(mutex_);
    return count_;
}

RigNameBudget& EngineRigNameBudget() noexcept {
    static constinit RigNameBudget budget;
    return budget;
}

} // namespace rocks
