#include <Abilities/EffectRuntimeRule.h>

namespace rocks {

EffectRuleState::~EffectRuleState() = default;

EffectRuntimeRule::~EffectRuntimeRule() = default;

Result<UniquePtr<EffectRuleState>>
EffectRuntimeRule::CreateState(Allocator& allocator) const noexcept {
    (void)allocator;
    return Result<UniquePtr<EffectRuleState>>::Success(UniquePtr<EffectRuleState>{});
}

bool EffectRuntimeRule::CanApply(EffectRuleContext& context) const noexcept {
    (void)context;
    return true;
}

void EffectRuntimeRule::OnApplied(EffectRuleContext& context) const noexcept {
    (void)context;
}

void EffectRuntimeRule::OnExecuted(EffectRuleContext& context) const noexcept {
    (void)context;
}

bool EffectRuntimeRule::OnAttached(EffectRuleContext& context) const noexcept {
    (void)context;
    return true;
}

void EffectRuntimeRule::OnInhibitionChanged(EffectRuleContext& context,
                                            bool inhibited) const noexcept {
    (void)context;
    (void)inhibited;
}

void EffectRuntimeRule::OnRemoved(EffectRuleContext& context,
                                  AbilityEffectRemoval reason) const noexcept {
    (void)context;
    (void)reason;
}

} // namespace rocks
