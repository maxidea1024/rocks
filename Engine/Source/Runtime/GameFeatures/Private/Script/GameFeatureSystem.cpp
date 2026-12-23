#include "../GameFeaturesLog.h"

#include <Core/Error.h>
#include <Engine/Engine.h>
#include <GameFeatures/GameFeatureState.generated.h>
#include <GameFeatures/GameFeatureSubsystem.h>
#include <GameFeatures/Script/GameFeatureSystem.generated.h>
#include <GameFeatures/Script/GameFeatureSystem.h>
#include <World/World.h>

namespace rocks {

GameFeatureSystem::GameFeatureSystem(Allocator& allocator) noexcept
    : ScriptWorldSystem(allocator), stateChanged(allocator), failed(allocator),
      allocator_(&allocator) {
}

GameFeatureSystem::~GameFeatureSystem() noexcept = default;

Result<void> GameFeatureSystem::OnBound() noexcept {
    GameFeatureSubsystem* const features = Features();
    if (features == nullptr) {
        return Result<void>::Success();
    }

    // 이 객체는 OnReleased에서 둘을 놓은 뒤에만 사라진다.
    auto changed = features->stateChanged.TryAddLambda(
        [this](StringView feature, GameFeatureState, GameFeatureState state) noexcept {
            Forward(stateChanged, feature, state);
        });
    if (!changed) {
        return Result<void>::Failure(changed.Error());
    }

    changedHandle_ = changed.Value();
    auto lost = features->failed.TryAddLambda(
        [this](StringView feature, GameFeatureState state, ErrorCode) noexcept {
            Forward(failed, feature, state);
        });
    if (!lost) {
        return Result<void>::Failure(lost.Error());
    }

    failedHandle_ = lost.Value();
    return Result<void>::Success();
}

void GameFeatureSystem::OnReleased() noexcept {
    // 하나라도 걸었으면 기능이 있는 엔진이다.
    if (changedHandle_.IsValid()) {
        GameFeatureSubsystem* const features = Features();
        (void)features->stateChanged.Remove(changedHandle_);
        (void)features->failed.Remove(failedHandle_);
        changedHandle_.Reset();
        failedHandle_.Reset();
    }
}

GameFeatureSubsystem* GameFeatureSystem::Features() const noexcept {
    World* const world = BoundWorld();
    const bool playing = world != nullptr && WorldSubsystemGameOnly(world);
    GameFeatureSubsystem* const features =
        playing ? GetEngineSubsystem<GameFeatureSubsystem>(*world) : nullptr;
    if (features == nullptr && !warnedMissing_) {
        warnedMissing_ = true;
        Log::Warning(LogGameFeatures, "Sparks 'GameFeatureSystem' does nothing: {Reason}",
                     world == nullptr ? StringView("its world was released")
                     : playing        ? StringView("this engine has no game features")
                                      : StringView("its world is not a game world"));
    }

    return features;
}

bool GameFeatureSystem::IsActive(StringView feature) const noexcept {
    const GameFeatureSubsystem* const features = Features();
    return features != nullptr && features->IsActive(feature);
}

Optional<GameFeatureState> GameFeatureSystem::StateOf(StringView feature) const noexcept {
    const GameFeatureSubsystem* const features = Features();
    return features != nullptr ? features->StateOf(feature) : Optional<GameFeatureState>();
}

bool GameFeatureSystem::SetTargetState(StringView feature, GameFeatureState state) const noexcept {
    GameFeatureSubsystem* const features = Features();
    if (features == nullptr) {
        return false;
    }

    auto asked = features->SetTargetState(feature, state);
    // 정책의 거절은 이미 이유와 함께 남았다.
    if (!asked && asked.Error() != ErrorCode::Unsupported) {
        Log::Warning(LogGameFeatures,
                     "Sparks 'GameFeatureSystem.SetTargetState' failed for '{Feature}': {Error}",
                     feature, ErrorCodeName(asked.Error()));
    }

    return asked.IsOk();
}

void GameFeatureSystem::Forward(Event<const String&, GameFeatureState>& event, StringView feature,
                                GameFeatureState state) noexcept {
    World* const world = BoundWorld();
    if (world == nullptr || !event.IsBound()) {
        return;
    }

    String name(*allocator_);
    if (auto named = name.TryAssign(feature); !named) {
        Log::Warning(LogGameFeatures, "Sparks was not told that {Feature} changed: {Error}",
                     feature, ErrorCodeName(named.Error()));
        return;
    }

    event.Broadcast(EventContext{world->Objects(), world->Access(), Handle()}, name, state);
}

} // namespace rocks
