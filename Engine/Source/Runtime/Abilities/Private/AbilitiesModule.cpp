#include <Abilities/Abilities.module.generated.h>
#include <Abilities/AbilitiesModule.h>
#include <Abilities/AbilityWorldSubsystem.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// Abilities 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). AbilityWorldSubsystem을 World
// catalog에 올린다.
class AbilitiesModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {AbilityWorldSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "Abilities",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterAbilitiesTypes(ModuleRegistration& registration) noexcept {
    return generated::Abilities::RegisterModuleTypes(registration);
}

} // namespace rocks

// Abilities 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::AbilitiesModule, Abilities)
