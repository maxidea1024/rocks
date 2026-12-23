#include <Engine/Engine.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <GameFeatures/GameFeatureSubsystem.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>

namespace rocks {
namespace {

// 기능이 없는 엔진(도구·엔진 샘플)의 게임에는 만들지 않는다.
bool EngineHasGameFeatures(const void* owner) noexcept {
    const GameInstance& game = *static_cast<const GameInstance*>(owner);
    return game.GetEngine().GetSubsystem<GameFeatureSubsystem>() != nullptr;
}

} // namespace

GameInstanceSubsystemType GameFeatureInstance::Type() noexcept {
    // 컴포넌트를 붙이는 action이 쓴다. 이것보다 먼저 World에 붙어야 한다.
    static const SubsystemKey dependencies[] = {SubsystemKeyOf<ActorExtensionSubsystem>()};
    return MakeSubsystemType<GameInstanceSubsystem, GameFeatureInstance>(
        "GameFeatures", dependencies, {}, &EngineHasGameFeatures);
}

Result<void> GameFeatureInstance::Initialize(GameInstance& game) noexcept {
    features_ = game.GetEngine().GetSubsystem<GameFeatureSubsystem>();
    lookup_ = game.SubsystemLookup();
    return Result<void>::Success();
}

void GameFeatureInstance::Deinitialize(GameInstance&) noexcept {
    if (joined_) {
        features_->RemoveInstance(*this);
        joined_ = false;
    }
}

Result<void> GameFeatureInstance::OnWorldOpening(GameInstance& game, World&,
                                                 const MapDesc&) noexcept {
    const NetMode mode = game.GetNetMode();
    if (joined_) {
        if (mode != netMode_) {
            netMode_ = mode;
            features_->ChangeInstanceNetMode(*this);
        }

        return Result<void>::Success();
    }

    netMode_ = mode;
    features_->EnterInitialStates();
    if (auto added = features_->AddInstance(*this); !added) {
        return added;
    }

    joined_ = true;
    return Result<void>::Success();
}

void* GameFeatureInstance::FindSubsystem(SubsystemKey key) const noexcept {
    return lookup_.find != nullptr ? lookup_.find(lookup_.context, key) : nullptr;
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::GameFeatureInstance)
