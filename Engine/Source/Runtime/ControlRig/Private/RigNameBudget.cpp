#include <ControlRig/RigNameBudget.h>
#include <Platform/Atomics.h>

namespace rocks {

bool RigNameBudget::TryTake() noexcept {
    // 다른 자료를 지키는 수가 아니라 세기만 한다.
    uint32 count = platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&count_);
    while (count < limit_) {
        if (platform::AtomicCompareExchangeWeak<platform::MemoryOrder::Relaxed,
                                                platform::MemoryOrder::Relaxed>(&count_, count,
                                                                                count + 1)) {
            return true;
        }
    }

    return false;
}

void RigNameBudget::GiveBack() noexcept {
    (void)platform::AtomicFetchSub<platform::MemoryOrder::Relaxed>(&count_, 1);
}

uint32 RigNameBudget::Count() const noexcept {
    return platform::AtomicLoad<platform::MemoryOrder::Relaxed>(&count_);
}

RigNameBudget& EngineRigNameBudget() noexcept {
    static constinit RigNameBudget budget;
    return budget;
}

} // namespace rocks
