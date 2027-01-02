#include "HlodConfig.h"

#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <Hlod/Hlod.module.generated.h>
#include <Hlod/HlodModule.h>
#include <Hlod/HlodSubsystem.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// 모듈이 시작할 때 HlodSubsystem을 World catalog에 올린다(Docs/Design/Hlod 1.6·6.2절).
class HlodModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterHlodConfig(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {HlodSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "Hlod",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterHlodTypes(ModuleRegistration& registration) noexcept {
    return generated::Hlod::RegisterModuleTypes(registration);
}

} // namespace rocks

// Hlod 모듈의 진입점이다(Docs/Design/Hlod 1.6절).
ROCKS_IMPLEMENT_MODULE(rocks::HlodModule, Hlod)
