#include "WatchAttributeFromTask.h"

#include <Abilities/AttributeChange.h>
#include <Abilities/Tasks/WaitAttributeRatioTask.h>
#include <Core/Math/MathUtility.h>

namespace rocks {

WaitAttributeRatioTask::WaitAttributeRatioTask(Allocator& allocator, Callback&& function,
                                               const Options& options) noexcept
    : AbilityConditionTask(allocator, Move(function), options.once), options_(options) {
}

Result<AbilityWatchHandle> WaitAttributeRatioTask::Watch(const AttributeKey& attribute) noexcept {
    return detail::WatchAttributeFromTask(AbilitySystem()->GetWorld(), system_, TaskAllocator(),
                                          attribute,
                                          [this](const AttributeChange&) noexcept { OnChange(); });
}

Result<void> WaitAttributeRatioTask::Prepare() noexcept {
    if (!math::IsFinite(options_.ratio)) {
        return Result<void>::Failure(ErrorCode::InvalidArgument);
    }

    const auto target = ResolveTarget(options_.target);
    if (!target) {
        return Result<void>::Failure(target.Error());
    }

    system_ = target.Value();
    // 자리를 미리 잡아 두면 바뀐 때에 실패하지 않는다.
    if (auto reserved = SetTimer(0.0); !reserved) {
        return reserved;
    }

    ClearTimer();
    auto numerator = Watch(options_.numerator);
    if (!numerator) {
        return Result<void>::Failure(numerator.Error());
    }

    auto denominator = Watch(options_.denominator);
    if (!denominator) {
        return Result<void>::Failure(denominator.Error());
    }

    numeratorWatch_ = Move(numerator.Value());
    denominatorWatch_ = Move(denominator.Value());
    (void)FindSets(AbilitySystem()->GetWorld());
    return Result<void>::Success();
}

bool WaitAttributeRatioTask::FindSets(World& world) noexcept {
    const ObjectHandle numerator = detail::AttachedSetOf(world, system_, options_.numerator);
    const ObjectHandle denominator = detail::AttachedSetOf(world, system_, options_.denominator);
    const bool same = numerator == numeratorSet_ && denominator == denominatorSet_;
    numeratorSet_ = numerator;
    denominatorSet_ = denominator;
    return same;
}

void WaitAttributeRatioTask::OnChange() noexcept {
    // 묶음이 떨어져 있는 동안은 맞지 않은 것이다.
    if (!FindSets(GetWorld())) {
        NoteMiss();
    }

    // 프레임마다 바뀌어도 처음 정한 때에 본다.
    if (!pending_) {
        pending_ = SetTimer(0.0).IsOk();
    }
}

void WaitAttributeRatioTask::OnTimer() noexcept {
    pending_ = false;
    Review();
}

void WaitAttributeRatioTask::OnDestroy(bool ownerFinished) noexcept {
    AbilityConditionTask::OnDestroy(ownerFinished);
    numeratorWatch_.Reset();
    denominatorWatch_.Reset();
}

bool WaitAttributeRatioTask::Holds() const noexcept {
    const Optional<float> numerator =
        detail::CurrentAttribute(GetWorld(), system_, options_.numerator);
    const Optional<float> denominator =
        detail::CurrentAttribute(GetWorld(), system_, options_.denominator);
    if (!numerator.HasValue() || !denominator.HasValue()) {
        return false;
    }

    if (denominator.Value() == 0.0f) {
        return IsMet();
    }

    return Compares(numerator.Value() / denominator.Value(), options_.until, options_.ratio);
}

} // namespace rocks
