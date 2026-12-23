#include "ActorExtensionCommands.h"

#include <Core/Module/ModuleEntry.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <ModularGameplay/ActorExtensionSubsystem.h>
#include <ModularGameplay/ModularGameplay.module.generated.h>
#include <ModularGameplay/ModularGameplayModule.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>

namespace rocks {
namespace {

// ModularGameplay 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). GameInstance Subsystem을
// 올리고 콘솔 명령을 등록한다.
class ModularGameplayModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return detail::RegisterActorExtensionCommands(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const GameInstanceSubsystemType types[] = {ActorExtensionSubsystem::Type()};
        return offer_.Offer(context.Services().Find<GameInstanceSubsystemCatalog>(),
                            "ModularGameplay", Span<const GameInstanceSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<GameInstanceSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterModularGameplayTypes(ModuleRegistration& registration) noexcept {
    return generated::ModularGameplay::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ModularGameplayModule, ModularGameplay)
