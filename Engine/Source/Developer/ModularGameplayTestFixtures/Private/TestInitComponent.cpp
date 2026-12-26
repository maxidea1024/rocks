#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <ModularGameplayTestFixtures/TestInitComponent.h>
#include <World/World.h>

namespace rocks::modular_gameplay_fixture {

Result<void> TestInitComponent::OnAwake() noexcept {
    return participation.Register(*this);
}

void TestInitComponent::OnStart() noexcept {
    if (watches) {
        (void)participation.Watch(*this, Name(), {}, false);
    }

    if (!chain.IsEmpty()) {
        (void)participation.TryChangeState(*this, chain[0]);
        CheckDefaultInitialization();
    }
}

void TestInitComponent::OnDestroy(EndPlayReason) noexcept {
    if (!forgetsToUnregister) {
        participation.Unregister(*this);
    }
}

bool TestInitComponent::CanChangeInitState(const ActorExtensionSubsystem& extensions, tags::TagId,
                                           tags::TagId desired) const noexcept {
    for (const InitWait& wait : waits) {
        if (wait.desired == desired &&
            !extensions.HasFeatureReachedInitState(GetOwner(), wait.feature, wait.required)) {
            return false;
        }
    }

    return true;
}

void TestInitComponent::OnInitStateChanging(ActorExtensionSubsystem&, tags::TagId,
                                            tags::TagId desired) noexcept {
    ++changes;
    if (desired != actAt) {
        return;
    }

    switch (act) {
    case InitChangingAct::None:
        break;
    case InitChangingAct::Unregister:
        participation.Unregister(*this);
        break;
    case InitChangingAct::DestroySelf:
        (void)GetWorld().DestroyComponent(Handle());
        break;
    case InitChangingAct::DestroyOwner:
        (void)GetWorld().DestroyActor(GetOwner());
        break;
    }
}

void TestInitComponent::OnActorInitStateChanged(const InitStateChange& change) noexcept {
    ++heard;
    const InitHeardAct now = heardAct;
    heardAct = InitHeardAct::None;
    switch (now) {
    case InitHeardAct::None:
        break;
    case InitHeardAct::Unregister:
        participation.Unregister(*this);
        return;
    case InitHeardAct::Watch:
        (void)participation.Watch(*this, watchNext, {}, false);
        return;
    }

    if (change.feature != feature) {
        CheckDefaultInitialization();
    }
}

void TestInitComponent::CheckDefaultInitialization() noexcept {
    ++checks;
    (void)participation.ContinueChain(*this, chain);
    if (pushesOthers) {
        (void)participation.CheckOthers(*this);
    }
}

} // namespace rocks::modular_gameplay_fixture
