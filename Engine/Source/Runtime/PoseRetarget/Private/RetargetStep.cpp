#include <PoseRetarget/RetargetStep.h>

namespace rocks {

Result<UniquePtr<RetargetStepWork>> RetargetStep::CreateWork(Allocator& allocator) const noexcept {
    return UniquePtr<RetargetStepWork>::TryMake(allocator);
}

Result<UniquePtr<RetargetDrivenSettings>>
RetargetStep::CreateDrivenSettings(Allocator&) const noexcept {
    return Result<UniquePtr<RetargetDrivenSettings>>::Success({});
}

} // namespace rocks
