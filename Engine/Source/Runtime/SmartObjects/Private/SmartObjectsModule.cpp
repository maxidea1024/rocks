#include "SmartObjectsSettingsRegistration.h"

#include <Core/Module/ModuleEntry.h>
#include <SmartObjects/SmartObjects.module.generated.h>
#include <SmartObjects/SmartObjectsModule.h>

namespace rocks {

namespace {

// SmartObjects 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). 설정은 HostSettings가 설정
// 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다.
class SmartObjectsModule final : public DefaultModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterSmartObjectSettings(context);
    }
};

} // namespace

Result<void> RegisterSmartObjectsTypes(ModuleRegistration& registration) noexcept {
    return generated::SmartObjects::RegisterModuleTypes(registration);
}

} // namespace rocks

// SmartObjects 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::SmartObjectsModule, SmartObjects)
