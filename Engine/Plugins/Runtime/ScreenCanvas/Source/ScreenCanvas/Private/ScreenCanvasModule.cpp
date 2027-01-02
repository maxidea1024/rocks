#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ScreenCanvas/ScreenCanvasSubsystem.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

#include "ScreenCanvasCVars.h"

namespace rocks {

namespace {

// ScreenCanvas 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). ScreenCanvasSubsystem을 World
// catalog에 올리고 콘솔 변수를 등록한다.
class ScreenCanvasModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterScreenCanvasCVars(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {ScreenCanvasSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "ScreenCanvas",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ScreenCanvasModule, ScreenCanvas)
