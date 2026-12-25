#include "GameFeaturesLog.h"

#include <Engine/Engine.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <GameFeatures/GameFeatureSubsystem.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Projects/ProjectPluginSet.h>

namespace rocks {
namespace {

// 기능이 없는 엔진(도구·엔진 샘플)의 게임에는 만들지 않는다.
bool EngineHasGameFeatures(const void* owner) noexcept {
    const GameInstance& game = *static_cast<const GameInstance*>(owner);
    const Engine& engine = game.GetEngine();
    if (engine.GetSubsystem<GameFeatureSubsystem>() != nullptr) {
        return true;
    }

    // 프로젝트는 기능을 켰는데 호스트가 엔진 목록에서 뺐다. 기능이 왜 없는지 알 길이 이것뿐이다.
    ModuleLoader* const modules = engine.Modules();
    const auto* const plugins =
        modules != nullptr ? modules->Services().Find<ProjectPluginSet>() : nullptr;
    for (usize index = 0; plugins != nullptr && index < plugins->Count(); ++index) {
        if (plugins->At(index).IsGameFeature()) {
            Log::Warning(
                LogGameFeatures,
                "The project enables game features such as {Feature}, but the host does "
                "not list GameFeatureSubsystem as an engine subsystem, so none can turn on",
                plugins->At(index).Name());
            break;
        }
    }

    return false;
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

Result<void> GameFeatureInstance::OnWorldOpening(GameInstance& game, World& world,
                                                 const MapDesc&) noexcept {
    if (auto listening = world.AddRegenerationHandleListener(&MarkRegenerated, this); !listening) {
        return listening;
    }

    // hook이 새 World와 모드를 보게 먼저 바꾼다.
    const NetMode previous = netMode_;
    netMode_ = game.GetNetMode();
    world_ = &world;
    regenerated_ = false;
    Result<void> opened = Result<void>::Success();
    if (joined_) {
        opened = features_->OpenInstanceWorld(*this, netMode_ != previous);
    } else {
        features_->EnterInitialStates();
        opened = features_->AddInstance(*this);
        joined_ = opened.IsOk();
    }

    if (!opened) {
        (void)world.RemoveRegenerationHandleListener(&MarkRegenerated, this);
        netMode_ = previous;
        world_ = nullptr;
    }

    return opened;
}

void GameFeatureInstance::OnWorldClosing(GameInstance&, World& world) noexcept {
    features_->CloseInstanceWorld(*this);
    // 이미 파괴된 World에는 지울 listener가 없다.
    (void)world.RemoveRegenerationHandleListener(&MarkRegenerated, this);
    world_ = nullptr;
    regenerated_ = false;
}

void GameFeatureInstance::OnPlayerJoined(GameInstance&, World&,
                                         ObjectHandle playerController) noexcept {
    features_->JoinInstancePlayer(*this, playerController);
}

void GameFeatureInstance::OnInstanceTick(GameInstance&) noexcept {
    if (!regenerated_) {
        return;
    }

    regenerated_ = false;
    features_->RegenerateInstanceActors(*this);
}

uint32 GameFeatureInstance::MarkRegenerated(void* owner, ActorRegenerationRemap, void*) noexcept {
    static_cast<GameFeatureInstance*>(owner)->regenerated_ = true;
    return 0;
}

void* GameFeatureInstance::FindSubsystem(SubsystemKey key) const noexcept {
    return lookup_.find != nullptr ? lookup_.find(lookup_.context, key) : nullptr;
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::GameFeatureInstance)
