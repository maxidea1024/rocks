#include "WorldStreamingConfig.h"

#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>
#include <WorldStreaming/WorldStreaming.module.generated.h>
#include <WorldStreaming/WorldStreamingModule.h>
#include <WorldStreaming/WorldStreamingSubsystem.h>

namespace rocks {

namespace {

// 모듈이 시작할 때 WorldStreamingSubsystem을 World catalog에 올린다(Docs/Design/EngineRuntime
// 40장).
class WorldStreamingModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterWorldStreamingConfig(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {WorldStreamingSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "WorldStreaming",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterWorldStreamingTypes(ModuleRegistration& registration) noexcept {
    return generated::WorldStreaming::RegisterModuleTypes(registration);
}

} // namespace rocks

// WorldStreaming 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::WorldStreamingModule, WorldStreaming)
