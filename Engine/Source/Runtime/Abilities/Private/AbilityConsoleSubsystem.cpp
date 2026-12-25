#include "AbilityConsoleSubsystem.h"

#include "AbilityCommands.h"

#include <Abilities/AbilitiesLog.h>
#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Move.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>

namespace rocks::detail {

GameInstanceSubsystemType AbilityConsoleSubsystem::Type() noexcept {
    return MakeSubsystemType<GameInstanceSubsystem, AbilityConsoleSubsystem>(
        "AbilityConsoleSubsystem");
}

Result<void> AbilityConsoleSubsystem::Initialize(GameInstance& game) noexcept {
    Engine& engine = game.GetEngine();
    auto made = UniquePtr<AbilityConsole>::TryMake(engine.GetAllocator(), engine.GetAllocator());
    if (!made) {
        return Result<void>::Failure(made.Error());
    }

    console_ = Move(made.Value());
    if (config::ConfigContext* const settings = engine.Settings()) {
        // 명령을 등록하지 않은 문맥일 수 있다. 명령이 없어도 게임은 된다.
        if (auto bound = BindAbilityCommands(*settings, *console_); !bound) {
            Log::Warning(LogAbilities, "The game.abilities commands are not available: {Error}",
                         ErrorCodeName(bound.Error()));
        }
    }

    return Result<void>::Success();
}

void AbilityConsoleSubsystem::Deinitialize(GameInstance& game) noexcept {
    if (config::ConfigContext* const settings = game.GetEngine().Settings()) {
        UnbindAbilityCommands(*settings, *console_);
    }

    console_.Reset();
}

Result<void> AbilityConsoleSubsystem::OnWorldOpening(GameInstance&, World& world,
                                                     const MapDesc&) noexcept {
    console_->Open(world);
    return Result<void>::Success();
}

void AbilityConsoleSubsystem::OnWorldClosing(GameInstance&, World& world) noexcept {
    console_->Close(world);
}

void AbilityConsoleSubsystem::OnInstanceTick(GameInstance&) noexcept {
    console_->Update();
}

} // namespace rocks::detail
