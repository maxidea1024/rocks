#include "AbilityCueSettings.h"

#include <AbilityCues/AbilityCueSubsystem.h>
#include <AbilityCues/AbilityCues.module.generated.h>
#include <AbilityCues/AbilityCuesModule.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// AbilityCues 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). AbilityCueSubsystem을 World
// catalog에 올린다.
class AbilityCuesModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterAbilityCueSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {AbilityCueSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "AbilityCues",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterAbilityCuesTypes(ModuleRegistration& registration) noexcept {
    return generated::AbilityCues::RegisterModuleTypes(registration);
}

} // namespace rocks

// AbilityCues 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::AbilityCuesModule, AbilityCues)
