#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ScreenCanvasBase/ScreenCanvasBase.module.generated.h>
#include <ScreenCanvasBase/ScreenCanvasBaseModule.h>
#include <ScreenCanvasBase/ScreenCanvasComponentList.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// ScreenCanvasBase 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). 컴포넌트 목록을 World
// catalog에 올린다.
class ScreenCanvasBaseModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {ScreenCanvasComponentList::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "ScreenCanvasBase",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterScreenCanvasBaseTypes(ModuleRegistration& registration) noexcept {
    return generated::ScreenCanvasBase::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ScreenCanvasBaseModule, ScreenCanvasBase)
