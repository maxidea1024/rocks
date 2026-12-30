#include "WorldConditionStateMemory.h"
#include "WorldConditionsLog.h"

#include <WorldConditions/WorldConditionInvalidator.h>

namespace rocks {

bool WorldConditionInvalidator::Invalidate() const noexcept {
    if (!bound_) {
        return false;
    }

    const SharedPtr<WorldConditionStateMemory> memory = memory_.Lock();
    if (memory.Get() == nullptr) {
        Log::Warning(LogWorldConditions,
                     "A condition result was invalidated after its state was destroyed; the "
                     "condition must remove its event subscription in Deactivate");
        return false;
    }

    memory->Invalidate(index_);
    return true;
}

bool WorldConditionInvalidator::IsValid() const noexcept {
    return bound_ && memory_.Lock().Get() != nullptr;
}

} // namespace rocks
