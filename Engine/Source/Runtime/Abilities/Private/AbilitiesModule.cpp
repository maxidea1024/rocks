#include "AbilityCommands.h"
#include "AbilityConsoleSubsystem.h"
#include "Debugger/AbilitiesDebuggerCategories.h"

#include <Abilities/Abilities.module.generated.h>
#include <Abilities/AbilitiesLog.h>
#include <Abilities/AbilitiesModule.h>
#include <Abilities/AbilityTraceTypes.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Module/ModuleEntry.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <GameplayDebugger/GameplayDebuggerCategoryOffer.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <TraceCapture/TraceSession.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// Abilities 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). AbilityWorldSubsystem과
// 콘솔을 다루는 GameInstance Subsystem을 엔진의 목록에 올리고, 콘솔 명령과 trace 채널을 등록한다.
class AbilitiesModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return detail::RegisterAbilityCommands(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType worldTypes[] = {AbilityWorldSubsystem::Type()};
        auto offered = worldOffer_.Offer(context.Services().Find<WorldSubsystemCatalog>(),
                                         "Abilities", Span<const WorldSubsystemType>(worldTypes));
        if (!offered) {
            return offered;
        }

        static const GameInstanceSubsystemType gameTypes[] = {
            detail::AbilityConsoleSubsystem::Type()};
        offered = gameOffer_.Offer(context.Services().Find<GameInstanceSubsystemCatalog>(),
                                   "Abilities", Span<const GameInstanceSubsystemType>(gameTypes));
        if (!offered) {
            return offered;
        }

        offered = debuggerOffer_.Offer(context.Services(), "Abilities",
                                       detail::AbilitiesDebuggerCategories());
        if (!offered) {
            return offered;
        }

        StartTracing(context);
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        StopTracing();
        debuggerOffer_.Withdraw();
        gameOffer_.Withdraw();
        worldOffer_.Withdraw();
    }

private:
    // 실행 중인 세션이 있으면 채널 `abilities`를 올린다. 기록은 진단 기능이라 올리지 못해도 모듈은
    // 시작한다.
    void StartTracing(ModuleStartContext& context) noexcept {
        TraceSession* const session = context.Services().Find<TraceSession>();
        if (session == nullptr || !session->IsRunning()) {
            return;
        }

        if (auto registered = RegisterAbilityTraceTypes(*session); !registered) {
            Log::Warning(LogAbilities, "The abilities trace channel is not available: {Error}",
                         ErrorCodeName(registered.Error()));
            return;
        }

        // 채널과 형이 이 모듈의 정적 데이터이므로 올린 동안 모듈을 붙잡는다.
        session_ = session;
        lease_ = context.Lease();
    }

    void StopTracing() noexcept {
        if (session_ != nullptr && session_->IsRunning()) {
            if (auto removed = UnregisterAbilityTraceTypes(*session_); !removed) {
                Log::Warning(LogAbilities,
                             "The abilities trace channel could not be unregistered: {Error}",
                             ErrorCodeName(removed.Error()));
            }
        }

        session_ = nullptr;
        lease_.Reset();
    }

    TraceSession* session_ = nullptr;
    ModuleLease lease_;
    SubsystemCatalogOffer<WorldSubsystemCatalog> worldOffer_;
    SubsystemCatalogOffer<GameInstanceSubsystemCatalog> gameOffer_;
    GameplayDebuggerCategoryOffer debuggerOffer_;
};

} // namespace

Result<void> RegisterAbilitiesTypes(ModuleRegistration& registration) noexcept {
    return generated::Abilities::RegisterModuleTypes(registration);
}

} // namespace rocks

// Abilities 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::AbilitiesModule, Abilities)
