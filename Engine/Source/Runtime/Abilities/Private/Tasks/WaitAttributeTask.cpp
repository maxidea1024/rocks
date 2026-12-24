#include "WatchAttributeFromTask.h"

#include <Abilities/AttributeChange.h>
#include <Abilities/Tasks/WaitAttributeTask.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

WaitAttributeTask::WaitAttributeTask(Allocator& allocator, Callback&& function,
                                     const Options& options) noexcept
    : AbilityConditionTask(allocator, Move(function), options.once), options_(options) {
}

Result<void> WaitAttributeTask::Prepare() noexcept {
    if (!math::IsFinite(options_.value)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    World& world = AbilitySystem()->GetWorld();
    auto watch =
        detail::WatchAttributeFromTask(world, target.Value(), TaskAllocator(), options_.attribute,
                                       [this](const AttributeChange& change) noexcept {
                                           current_ = change.now;
                                           Review();
                                       });
    if (!watch) {
        return Result<void>::Failure(watch.Error());
    }

    watch_ = Move(watch.Value());
    current_ = detail::CurrentAttribute(world, target.Value(), options_.attribute).Value();
    return Result<void>::Success();
}

void WaitAttributeTask::OnDestroy(bool ownerFinished) noexcept {
    AbilityConditionTask::OnDestroy(ownerFinished);
    watch_.Reset();
}

bool WaitAttributeTask::Holds() const noexcept {
    return Compares(current_, options_.until, options_.value);
}

} // namespace rocks
