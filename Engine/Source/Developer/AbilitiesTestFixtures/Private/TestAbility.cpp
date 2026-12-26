#include <Abilities/AbilityActivationReasons.h>
#include <Abilities/AbilityEffectSpec.h>
#include <AbilitiesTestFixtures/TestAbility.h>
#include <AbilitiesTestFixtures/TestAbilityProbe.h>

namespace rocks::abilities_fixture {

namespace {

void TellCall(TestAbilityCall call, const TestAbility& ability, bool cancelled = false) noexcept {
    TestAbilityProbe* const probe = TestAbilityProbe::Current();
    if (probe != nullptr && probe->onCall) {
        probe->onCall(call, ability, cancelled);
    }
}

void TellAndRun(TestAbilityCall call, TestAbility& ability, bool cancelled = false) noexcept {
    TellCall(call, ability, cancelled);
    TestAbilityProbe* const probe = TestAbilityProbe::Current();
    if (probe != nullptr && probe->hook) {
        probe->hook(call, ability);
    }
}

void TellContext(TestAbilityCall call, const AbilityActivationContext& context) noexcept {
    TestAbilityProbe* const probe = TestAbilityProbe::Current();
    if (probe != nullptr && probe->onContext) {
        probe->onContext(call, context);
    }
}

} // namespace

TestAbility::~TestAbility() noexcept {
}

bool TestAbility::CanActivate(const AbilityActivationContext& context,
                              AbilityActivationReasons& reasons) const noexcept {
    TellContext(TestAbilityCall::CanActivate, context);
    TellCall(TestAbilityCall::CanActivate, *this);
    TestAbilityProbe* const probe = TestAbilityProbe::Current();
    if (probe == nullptr) {
        return true;
    }

    if (probe->whileAsked) {
        probe->whileAsked(*this);
    }

    if (!probe->allows) {
        (void)reasons.Add(probe->reason);
    }

    return probe->allows;
}

Result<void> TestAbility::PrepareCost(AbilityEffectSpec& cost) const noexcept {
    TestAbilityProbe* const probe = TestAbilityProbe::Current();
    return probe != nullptr && probe->prepareCost ? probe->prepareCost(*this, cost)
                                                  : Result<void>::Success();
}

Result<void> TestAbility::PrepareCooldown(AbilityEffectSpec& cooldown) const noexcept {
    TestAbilityProbe* const probe = TestAbilityProbe::Current();
    return probe != nullptr && probe->prepareCooldown ? probe->prepareCooldown(*this, cooldown)
                                                      : Result<void>::Success();
}

bool TestAbility::CanPayExtraCost() const noexcept {
    TestAbilityProbe* const probe = TestAbilityProbe::Current();
    return probe == nullptr || !probe->affordsExtra || probe->affordsExtra(*this);
}

void TestAbility::PayExtraCost() noexcept {
    TestAbilityProbe* const probe = TestAbilityProbe::Current();
    if (probe != nullptr && probe->payExtra) {
        probe->payExtra(*this);
    }
}

void TestAbility::OnActivate(const AbilityActivationContext& context) noexcept {
    TellContext(TestAbilityCall::Activate, context);
    ++activations;
    TellAndRun(TestAbilityCall::Activate, *this);
    if (endsAtOnce) {
        (void)End();
    }
}

void TestAbility::OnEnd(bool cancelled) noexcept {
    TellAndRun(TestAbilityCall::End, *this, cancelled);
}

void TestAbility::OnGranted() noexcept {
    TellAndRun(TestAbilityCall::Granted, *this);
}

void TestAbility::OnRemoved() noexcept {
    TellAndRun(TestAbilityCall::Removed, *this);
}

void TestAbility::OnAvatarSet() noexcept {
    TellAndRun(TestAbilityCall::AvatarSet, *this);
}

void TestAbility::OnInputPressed() noexcept {
    TellAndRun(TestAbilityCall::InputPressed, *this);
}

void TestAbility::OnInputReleased() noexcept {
    TellAndRun(TestAbilityCall::InputReleased, *this);
}

} // namespace rocks::abilities_fixture
