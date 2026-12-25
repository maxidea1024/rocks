#pragma once

#include <Core/Text/String.h>
#include <GameFeatures/GameFeatureActionRun.h>
#include <GameFeaturesTestFixtures/TestFeatureProbe.h>

namespace rocks::game_feature_fixture {

// probe에 hook을 알린다. probe가 없으면 성공이다.
Result<void> NotifyTestFeatureProbe(TestFeatureHook hook, StringView feature, StringView label,
                                    const TestFeatureProbe::Context& context = {}) noexcept;

// TestFeatureAction의 실행 객체다. 모든 hook을 probe에 알린다.
class TestFeatureRun final : public GameFeatureActionRun {
public:
    explicit TestFeatureRun(Allocator& allocator) noexcept
        : feature_(allocator), label_(allocator) {
    }

    ~TestFeatureRun() override;

    Result<void> Name(StringView feature, StringView label) noexcept;

    Result<void> OnRegistering() noexcept override;
    void OnUnregistering() noexcept override;
    Result<void> OnLoading() noexcept override;
    void OnUnloading() noexcept override;
    Result<void> OnActivating(GameFeatureActivation& activation) noexcept override;
    void OnDeactivating(GameFeatureDeactivation& deactivation) noexcept override;
    Result<void> OnInstanceAdded(GameFeatureInstance& instance) noexcept override;
    void OnInstanceRemoved(GameFeatureInstance& instance) noexcept override;
    void OnInstanceNetModeChanged(GameFeatureInstance& instance) noexcept override;
    Result<void> OnWorldAdded(GameFeatureInstance& instance, World& world) noexcept override;
    void OnWorldRemoved(GameFeatureInstance& instance, World& world) noexcept override;
    void OnPlayerJoined(GameFeatureInstance& instance, World& world,
                        ObjectHandle playerController) noexcept override;
    void OnActorsRegenerated(GameFeatureInstance& instance, World& world) noexcept override;

private:
    String feature_;
    String label_;
};

} // namespace rocks::game_feature_fixture
