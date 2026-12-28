#include <AnimationBudget/AnimationBudgetSubsystem.h>
#include <AnimationBudget/AnimationBudgetSystem.generated.h>
#include <AnimationBudget/AnimationBudgetSystem.h>

namespace rocks {

namespace {

AnimationBudgetSubsystem* FindAnimationBudget(const ScriptWorldSystem& system) noexcept {
    const World* const world = system.BoundWorld();
    return world != nullptr ? world->GetSubsystem<AnimationBudgetSubsystem>() : nullptr;
}

} // namespace

AnimationBudgetSystem::AnimationBudgetSystem(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator) {
}

void AnimationBudgetSystem::SetEnabled(bool enabled) const noexcept {
    if (auto* const budget = FindAnimationBudget(*this)) {
        budget->SetEnabled(enabled);
    }
}

bool AnimationBudgetSystem::IsEnabled() const noexcept {
    const auto* const budget = FindAnimationBudget(*this);
    return budget != nullptr && budget->IsEnabled();
}

void AnimationBudgetSystem::SetParameters(
    const AnimationBudgetParameters& parameters) const noexcept {
    if (auto* const budget = FindAnimationBudget(*this)) {
        budget->SetParameters(parameters);
    }
}

void AnimationBudgetSystem::ResetParameters() const noexcept {
    if (auto* const budget = FindAnimationBudget(*this)) {
        budget->ResetParameters();
    }
}

Result<void> AnimationBudgetSystem::AddExternalTime(float milliseconds) const noexcept {
    if (auto* const budget = FindAnimationBudget(*this)) {
        return budget->AddExternalTime(milliseconds);
    }

    // 배분기가 없는 World에서도 잘못 쓴 값은 알린다.
    return AnimationBudgetSubsystem::IsValidTime(milliseconds)
               ? Result<void>::Success()
               : Result<void>::Failure(ErrorCode::InvalidArgument);
}

AnimationBudgetStats AnimationBudgetSystem::Stats() const noexcept {
    const auto* const budget = FindAnimationBudget(*this);
    return budget != nullptr ? budget->Stats() : AnimationBudgetStats{};
}

} // namespace rocks
