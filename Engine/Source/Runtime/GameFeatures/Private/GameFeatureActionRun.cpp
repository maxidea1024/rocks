#include <GameFeatures/GameFeatureActionRun.h>

namespace rocks {

Result<void> GameFeatureActionRun::OnRegistering() noexcept {
    return Result<void>::Success();
}

void GameFeatureActionRun::OnUnregistering() noexcept {
}

Result<void> GameFeatureActionRun::OnLoading() noexcept {
    return Result<void>::Success();
}

void GameFeatureActionRun::OnUnloading() noexcept {
}

Result<void> GameFeatureActionRun::OnActivating(GameFeatureActivation& activation) noexcept {
    (void)activation;
    return Result<void>::Success();
}

void GameFeatureActionRun::OnDeactivating(GameFeatureDeactivation& deactivation) noexcept {
    (void)deactivation;
}

Result<void> GameFeatureActionRun::OnInstanceAdded(GameFeatureInstance& instance) noexcept {
    (void)instance;
    return Result<void>::Success();
}

void GameFeatureActionRun::OnInstanceRemoved(GameFeatureInstance& instance) noexcept {
    (void)instance;
}

void GameFeatureActionRun::OnInstanceNetModeChanged(GameFeatureInstance& instance) noexcept {
    (void)instance;
}

Result<void> GameFeatureActionRun::OnWorldAdded(GameFeatureInstance& instance,
                                                World& world) noexcept {
    (void)instance;
    (void)world;
    return Result<void>::Success();
}

void GameFeatureActionRun::OnWorldRemoved(GameFeatureInstance& instance, World& world) noexcept {
    (void)instance;
    (void)world;
}

void GameFeatureActionRun::OnPlayerJoined(GameFeatureInstance& instance, World& world,
                                          ObjectHandle playerController) noexcept {
    (void)instance;
    (void)world;
    (void)playerController;
}

void GameFeatureActionRun::OnActorsRegenerated(GameFeatureInstance& instance,
                                               World& world) noexcept {
    (void)instance;
    (void)world;
}

} // namespace rocks
