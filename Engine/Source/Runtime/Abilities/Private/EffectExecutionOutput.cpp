#include "AttributeAggregate.h"

#include <Abilities/EffectExecutionOutput.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

void EffectExecutionOutput::Add(const AttributeKey& attribute, AttributeOp op,
                                float magnitude) noexcept {
    if (error_ != ErrorCode::None) {
        return;
    }

    if (!attribute.IsValid() || !math::IsFinite(magnitude)) {
        error_ = ErrorCode::InvalidArgument;
        return;
    }

    if (auto added = changes_.TryPushBack(Change{attribute, op, magnitude}); !added) {
        error_ = added.Error();
    }
}

Result<void> EffectExecutionOutput::Finish(uint32 stacks) noexcept {
    if (error_ != ErrorCode::None) {
        return Result<void>::Failure(error_);
    }

    for (Change& change : changes_) {
        if (!handlesStacks_) {
            change.magnitude = detail::StackAttributeMagnitude(change.op, change.magnitude,
                                                               static_cast<float>(stacks));
        }

        if (!math::IsFinite(change.magnitude)) {
            return Result<void>::Failure(ErrorCode::InvalidArgument);
        }
    }

    return Result<void>::Success();
}

} // namespace rocks
