#include <GameFeatures/GameFeatureSubsystem.h>

#include "GameFeatureCommands.h"
#include "GameFeatureMachine.h"
#include "GameFeatureSettings.h"
#include "GameFeaturesLog.h"

#include <Config/ConfigContext.h>
#include <Core/Error.h>
#include <EngineAssets/EngineAssetsSubsystem.h>
#include <GameFeatures/GameFeaturePolicy.h>
#include <ModuleLoader/ModuleLoader.h>
#include <Platform/Fatal.h>
#include <Projects/ProjectPluginSet.h>

namespace rocks {

EngineSubsystemType GameFeatureSubsystem::Type() noexcept {
    static const SubsystemKey dependencies[] = {SubsystemKeyOf<EngineAssetsSubsystem>()};
    EngineSubsystemType type;
    type.key = SubsystemKeyOf<GameFeatureSubsystem>();
    type.name = "GameFeatures";
    type.create = [](Allocator& allocator) noexcept -> Result<UniquePtr<EngineSubsystem>> {
        auto created = UniquePtr<GameFeatureSubsystem>::TryMake(allocator, allocator);
        if (!created) {
            return Result<UniquePtr<EngineSubsystem>>::Failure(created.Error());
        }

        return Result<UniquePtr<EngineSubsystem>>::Success(
            UniquePtr<EngineSubsystem>(Move(created.Value())));
    };
    type.dependencies = dependencies;
    return type;
}

GameFeatureSubsystem::GameFeatureSubsystem(Allocator& allocator) noexcept
    : stateChanged(allocator), failed(allocator), allocator_(allocator) {
}

GameFeatureSubsystem::~GameFeatureSubsystem() = default;

Result<void> GameFeatureSubsystem::Initialize(Engine& engine) noexcept {
    // 필수 의존이라 언제나 있다.
    AssetManager& assets = engine.GetSubsystem<EngineAssetsSubsystem>()->Manager();
    auto machine = UniquePtr<detail::GameFeatureMachine>::TryMake(allocator_, allocator_, engine,
                                                                  assets, *this);
    if (!machine) {
        return Result<void>::Failure(machine.Error());
    }

    const HostServices& services = engine.Modules()->Services();
    if (auto built = machine.Value()->Build(services.Find<ProjectPluginSet>(),
                                            services.Find<GameFeaturePolicy>(),
                                            detail::GameFeaturesVar.Get());
        !built) {
        return built;
    }

    machine_ = Move(machine.Value());
    if (config::ConfigContext* settings = engine.Settings()) {
        // 명령이 없어도 게임은 된다.
        if (auto bound = detail::BindGameFeatureCommands(*settings, *this); !bound) {
            Log::Warning(LogGameFeatures, "The game feature commands are not available: {Error}",
                         ErrorCodeName(bound.Error()));
        }
    }

    return Result<void>::Success();
}

void GameFeatureSubsystem::OnFrameBegin(Engine& engine) noexcept {
    machine_->Advance(engine.Time().deltaSeconds);
}

void GameFeatureSubsystem::BeginShutdown(Engine&) noexcept {
    machine_->Shutdown();
}

void GameFeatureSubsystem::Deinitialize(Engine& engine) noexcept {
    if (config::ConfigContext* settings = engine.Settings()) {
        detail::UnbindGameFeatureCommands(*settings, *this);
    }

    // 시작에 실패한 엔진은 BeginShutdown 없이 정리한다.
    machine_->Shutdown();
    machine_.Reset();
}

Result<void> GameFeatureSubsystem::SetTargetState(StringView feature, GameFeatureState target,
                                                  GameFeatureCallback&& done) noexcept {
    return machine_ ? machine_->SetTargetState(feature, target, Move(done))
                    : Result<void>::Failure(ErrorCode::ShuttingDown);
}

void GameFeatureSubsystem::EnterInitialStates() noexcept {
    machine_->EnterInitialStates();
}

Result<void> GameFeatureSubsystem::AddInstance(GameFeatureInstance& instance) noexcept {
    return machine_->AddInstance(instance);
}

Result<void> GameFeatureSubsystem::OpenInstanceWorld(GameFeatureInstance& instance,
                                                     bool netModeChanged) noexcept {
    return machine_->OpenWorld(instance, netModeChanged);
}

void GameFeatureSubsystem::CloseInstanceWorld(GameFeatureInstance& instance) noexcept {
    machine_->CloseWorld(instance);
}

void GameFeatureSubsystem::JoinInstancePlayer(GameFeatureInstance& instance,
                                              ObjectHandle playerController) noexcept {
    machine_->JoinPlayer(instance, playerController);
}

void GameFeatureSubsystem::RegenerateInstanceActors(GameFeatureInstance& instance) noexcept {
    machine_->RegenerateActors(instance);
}

void GameFeatureSubsystem::RemoveInstance(GameFeatureInstance& instance) noexcept {
    machine_->RemoveInstance(instance);
}

Optional<GameFeatureState> GameFeatureSubsystem::StateOf(StringView feature) const noexcept {
    const detail::GameFeatureRecord* record = machine_->Find(feature);
    return record != nullptr ? Optional<GameFeatureState>(record->state)
                             : Optional<GameFeatureState>();
}

bool GameFeatureSubsystem::IsActive(StringView feature) const noexcept {
    const detail::GameFeatureRecord* record = machine_->Find(feature);
    return record != nullptr && record->state == GameFeatureState::Active &&
           record->step == detail::GameFeatureStep::None;
}

StringView GameFeatureSubsystem::LastError(StringView feature) const noexcept {
    const detail::GameFeatureRecord* record = machine_->Find(feature);
    return record != nullptr ? record->lastError.View() : StringView();
}

usize GameFeatureSubsystem::Count() const noexcept {
    return machine_->Count();
}

GameFeatureInfo GameFeatureSubsystem::At(usize index) const noexcept {
    return machine_->At(index);
}

Result<void> GameFeatureSubsystem::Describe(StringBuilderBase& out) const noexcept {
    return machine_->Describe(out);
}

} // namespace rocks

ROCKS_DEFINE_NATIVE_TYPE_KEY(rocks::GameFeatureSubsystem)
