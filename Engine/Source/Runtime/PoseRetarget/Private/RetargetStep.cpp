#include <PoseRetarget/RetargetStep.h>

namespace rocks {

Result<UniquePtr<RetargetStepWork>> RetargetStep::CreateWork(Allocator& allocator) const noexcept {
    return UniquePtr<RetargetStepWork>::TryMake(allocator);
}

} // namespace rocks
