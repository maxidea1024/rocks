#include "Debugger/SmartObjectDebuggerCategories.h"
#include "SmartObjectsSettingsRegistration.h"

#include <Core/Module/ModuleEntry.h>
#include <GameplayDebugger/GameplayDebuggerCategoryOffer.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <SmartObjects/SmartObjectSubsystem.h>
#include <SmartObjects/SmartObjects.module.generated.h>
#include <SmartObjects/SmartObjectsModule.h>
#include <SmartObjects/Testing/SmartObjectTestSubsystem.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// SmartObjects 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). 설정은 HostSettings가 설정
// 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다.
class SmartObjectsModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterSmartObjectSettings(context);
    }

    // Subsystem을 World catalog에, SmartObject 항목을 게임플레이 디버거에 올린다.
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {SmartObjectSubsystem::Type(),
                                                   SmartObjectTestSubsystem::Type()};
        auto offered = offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(),
                                    "SmartObjects", Span<const WorldSubsystemType>(types));
        if (!offered) {
            return offered;
        }

        return debuggerOffer_.Offer(context.Services(), "SmartObjects",
                                    detail::SmartObjectDebuggerCategories());
    }

    void Shutdown() noexcept override {
        debuggerOffer_.Withdraw();
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
    GameplayDebuggerCategoryOffer debuggerOffer_;
};

} // namespace

Result<void> RegisterSmartObjectsTypes(ModuleRegistration& registration) noexcept {
    return generated::SmartObjects::RegisterModuleTypes(registration);
}

} // namespace rocks

// SmartObjects 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::SmartObjectsModule, SmartObjects)
