#include "TestFeatureRun.h"

namespace rocks::game_feature_fixture {
namespace {

TestFeatureProbe* ActiveProbe = nullptr;

} // namespace

void SetTestFeatureProbe(TestFeatureProbe* probe) noexcept {
    ActiveProbe = probe;
}

Result<void> NotifyTestFeatureProbe(TestFeatureHook hook, StringView feature, StringView label,
                                    const TestFeatureProbe::Context& context) noexcept {
    return ActiveProbe != nullptr ? ActiveProbe->OnFeatureHook(hook, feature, label, context)
                                  : Result<void>::Success();
}

TestFeatureRun::~TestFeatureRun() {
    (void)NotifyTestFeatureProbe(TestFeatureHook::Gone, feature_.View(), label_.View());
}

Result<void> TestFeatureRun::Name(StringView feature, StringView label) noexcept {
    if (auto named = feature_.TryAssign(feature); !named) {
        return named;
    }

    return label_.TryAssign(label);
}

Result<void> TestFeatureRun::OnRegistering() noexcept {
    return NotifyTestFeatureProbe(TestFeatureHook::Registering, feature_.View(), label_.View());
}

void TestFeatureRun::OnUnregistering() noexcept {
    (void)NotifyTestFeatureProbe(TestFeatureHook::Unregistering, feature_.View(), label_.View());
}

Result<void> TestFeatureRun::OnLoading() noexcept {
    return NotifyTestFeatureProbe(TestFeatureHook::Loading, feature_.View(), label_.View());
}

void TestFeatureRun::OnUnloading() noexcept {
    (void)NotifyTestFeatureProbe(TestFeatureHook::Unloading, feature_.View(), label_.View());
}

Result<void> TestFeatureRun::OnActivating(GameFeatureActivation&) noexcept {
    return NotifyTestFeatureProbe(TestFeatureHook::Activating, feature_.View(), label_.View());
}

void TestFeatureRun::OnDeactivating(GameFeatureDeactivation& deactivation) noexcept {
    (void)NotifyTestFeatureProbe(TestFeatureHook::Deactivating, feature_.View(), label_.View(),
                                 {.deactivation = &deactivation});
}

Result<void> TestFeatureRun::OnInstanceAdded(GameFeatureInstance& instance) noexcept {
    return NotifyTestFeatureProbe(TestFeatureHook::InstanceAdded, feature_.View(), label_.View(),
                                  {.instance = &instance});
}

void TestFeatureRun::OnInstanceRemoved(GameFeatureInstance& instance) noexcept {
    (void)NotifyTestFeatureProbe(TestFeatureHook::InstanceRemoved, feature_.View(), label_.View(),
                                 {.instance = &instance});
}

void TestFeatureRun::OnInstanceNetModeChanged(GameFeatureInstance& instance) noexcept {
    (void)NotifyTestFeatureProbe(TestFeatureHook::InstanceNetModeChanged, feature_.View(),
                                 label_.View(), {.instance = &instance});
}

Result<void> TestFeatureRun::OnWorldAdded(GameFeatureInstance& instance, World& world) noexcept {
    return NotifyTestFeatureProbe(TestFeatureHook::WorldAdded, feature_.View(), label_.View(),
                                  {.instance = &instance, .world = &world});
}

void TestFeatureRun::OnWorldRemoved(GameFeatureInstance& instance, World& world) noexcept {
    (void)NotifyTestFeatureProbe(TestFeatureHook::WorldRemoved, feature_.View(), label_.View(),
                                 {.instance = &instance, .world = &world});
}

void TestFeatureRun::OnPlayerJoined(GameFeatureInstance& instance, World& world,
                                    ObjectHandle playerController) noexcept {
    (void)NotifyTestFeatureProbe(
        TestFeatureHook::PlayerJoined, feature_.View(), label_.View(),
        {.instance = &instance, .world = &world, .playerController = playerController});
}

void TestFeatureRun::OnActorsRegenerated(GameFeatureInstance& instance, World& world) noexcept {
    (void)NotifyTestFeatureProbe(TestFeatureHook::ActorsRegenerated, feature_.View(), label_.View(),
                                 {.instance = &instance, .world = &world});
}

} // namespace rocks::game_feature_fixture
