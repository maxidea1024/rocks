#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>
#include <WorldText/TextRenderSubsystem.h>
#include <WorldText/WorldText.module.generated.h>
#include <WorldText/WorldTextModule.h>

namespace rocks {

namespace {

// WorldText 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). TextRenderSubsystem을 World
// catalog에 올린다.
class WorldTextModuleImplementation final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {TextRenderSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "WorldText",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterWorldTextTypes(ModuleRegistration& registration) noexcept {
    return generated::WorldText::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::WorldTextModuleImplementation, WorldText)
