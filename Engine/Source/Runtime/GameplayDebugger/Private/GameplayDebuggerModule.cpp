#include <GameplayDebugger/GameplayDebuggerModule.h>

#include "DebuggerCommands.h"
#include "DebuggerGameSubsystem.h"
#include "GameplayDebuggerLog.h"

#include <Config/ConfigContext.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <GameplayDebugger/GameplayDebugger.module.generated.h>
#include <GameplayDebugger/GameplayDebuggerCatalog.h>
#include <GameplayDebugger/GameplayDebuggerSettings.generated.h>
#include <GameplayDebugger/GameplayDebuggerSettings.h>
#include <GameplayDebugger/GameplayDebuggerSubsystem.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// GameplayDebugger 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). 항목의 목록을 서비스로
// 올리고, 디버거와 그것을 게임에 잇는 Subsystem을 엔진의 목록에 올린다. 설정과 명령은 설정 파일을
// 읽기 전에 등록한다.
class GameplayDebuggerModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        auto registered = context.RegisterSettings<GameplayDebuggerSettings>();
        return registered ? detail::RegisterDebuggerCommands(context) : Move(registered);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto catalog = UniquePtr<GameplayDebuggerCatalog>::TryMake(allocator_, allocator_);
        if (!catalog) {
            return Result<void>::Failure(catalog.Error());
        }

        if (auto registered = context.Services().Register(*catalog.Value()); !registered) {
            Log::Error(LogGameplayDebugger,
                       "The gameplay debugger catalog could not be offered as a host service: "
                       "{Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        services_ = &context.Services();
        catalog_ = Move(catalog.Value());
        auto offered = OfferSubsystems(context);
        if (!offered) {
            Shutdown();
        }

        return offered;
    }

    void Shutdown() noexcept override {
        gameOffer_.Withdraw();
        worldOffer_.Withdraw();
        if (catalog_) {
            (void)services_->Unregister(*catalog_);
            catalog_.Reset();
        }

        services_ = nullptr;
    }

private:
    Result<void> OfferSubsystems(ModuleStartContext& context) noexcept {
        static const WorldSubsystemType worldTypes[] = {GameplayDebuggerSubsystem::Type()};
        auto offered =
            worldOffer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "GameplayDebugger",
                              Span<const WorldSubsystemType>(worldTypes));
        if (!offered) {
            return offered;
        }

        static const GameInstanceSubsystemType gameTypes[] = {
            detail::DebuggerGameSubsystem::Type()};
        return gameOffer_.Offer(context.Services().Find<GameInstanceSubsystemCatalog>(),
                                "GameplayDebugger",
                                Span<const GameInstanceSubsystemType>(gameTypes));
    }

    // 목록의 할당자다. 모듈과 수명이 같다.
    SystemAllocator allocator_;
    HostServices* services_ = nullptr;
    UniquePtr<GameplayDebuggerCatalog> catalog_;
    SubsystemCatalogOffer<WorldSubsystemCatalog> worldOffer_;
    SubsystemCatalogOffer<GameInstanceSubsystemCatalog> gameOffer_;
};

} // namespace

Result<void> RegisterGameplayDebuggerTypes(ModuleRegistration& registration) noexcept {
    return generated::GameplayDebugger::RegisterModuleTypes(registration);
}

} // namespace rocks

// GameplayDebugger 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::GameplayDebuggerModule, GameplayDebugger)
