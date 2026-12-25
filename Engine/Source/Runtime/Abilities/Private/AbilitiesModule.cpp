#include "AbilityCommands.h"
#include "AbilityConsoleSubsystem.h"

#include <Abilities/Abilities.module.generated.h>
#include <Abilities/AbilitiesModule.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Core/Module/ModuleEntry.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// Abilities 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). AbilityWorldSubsystem과
// 콘솔을 다루는 GameInstance Subsystem을 엔진의 목록에 올리고, 콘솔 명령을 등록한다.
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
        return gameOffer_.Offer(context.Services().Find<GameInstanceSubsystemCatalog>(),
                                "Abilities", Span<const GameInstanceSubsystemType>(gameTypes));
    }

    void Shutdown() noexcept override {
        gameOffer_.Withdraw();
        worldOffer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> worldOffer_;
    SubsystemCatalogOffer<GameInstanceSubsystemCatalog> gameOffer_;
};

} // namespace

Result<void> RegisterAbilitiesTypes(ModuleRegistration& registration) noexcept {
    return generated::Abilities::RegisterModuleTypes(registration);
}

} // namespace rocks

// Abilities 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::AbilitiesModule, Abilities)
