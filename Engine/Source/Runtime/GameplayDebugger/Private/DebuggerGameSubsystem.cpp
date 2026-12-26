#include "DebuggerGameSubsystem.h"

#include "DebuggerCommands.h"
#include "GameplayDebuggerLog.h"

#include <Config/ConfigContext.h>
#include <Engine/Engine.h>
#include <Gameplay/GameInstance.generated.h>
#include <GameplayDebugger/GameplayDebuggerCatalog.h>
#include <GameplayDebugger/GameplayDebuggerSubsystem.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleLoader.h>
#include <World/World.h>

namespace rocks::detail {

GameInstanceSubsystemType DebuggerGameSubsystem::Type() noexcept {
    return MakeSubsystemType<GameInstanceSubsystem, DebuggerGameSubsystem>("GameplayDebuggerGame");
}

Result<void> DebuggerGameSubsystem::Initialize(GameInstance& game) noexcept {
    if (config::ConfigContext* const settings = game.GetEngine().Settings()) {
        // 명령을 등록하지 않은 문맥일 수 있다. 명령이 없어도 게임은 된다.
        if (auto bound = BindDebuggerCommands(*settings, console_); !bound) {
            Log::Warning(LogGameplayDebugger,
                         "The game.debugger commands are not available: {Error}",
                         ErrorCodeName(bound.Error()));
        }
    }

    return Result<void>::Success();
}

void DebuggerGameSubsystem::Deinitialize(GameInstance& game) noexcept {
    if (config::ConfigContext* const settings = game.GetEngine().Settings()) {
        UnbindDebuggerCommands(*settings, console_);
    }
}

Result<void> DebuggerGameSubsystem::OnWorldOpening(GameInstance& game, World& world,
                                                   const MapDesc&) noexcept {
    console_.Open(world);
    auto* const debugger = world.GetSubsystem<GameplayDebuggerSubsystem>();
    ModuleLoader* const modules = game.GetEngine().Modules();
    const auto* const catalog =
        modules != nullptr ? modules->Services().Find<GameplayDebuggerCatalog>() : nullptr;
    if (debugger == nullptr || catalog == nullptr) {
        return Result<void>::Success();
    }

    // 진단 도구라 잇지 못해도 게임은 시작한다.
    if (auto connected = debugger->Connect(game, *catalog); !connected) {
        Log::Warning(LogGameplayDebugger, "The gameplay debugger is not available: {Error}",
                     ErrorCodeName(connected.Error()));
    }

    return Result<void>::Success();
}

void DebuggerGameSubsystem::OnWorldClosing(GameInstance&, World& world) noexcept {
    console_.Close(world);
    if (auto* const debugger = world.GetSubsystem<GameplayDebuggerSubsystem>()) {
        debugger->Disconnect();
    }
}

} // namespace rocks::detail
