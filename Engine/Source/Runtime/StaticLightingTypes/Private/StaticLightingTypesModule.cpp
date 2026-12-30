#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <StaticLightingTypes/StaticLightingSettings.generated.h>
#include <StaticLightingTypes/StaticLightingSettings.h>
#include <StaticLightingTypes/StaticLightingTypes.module.generated.h>
#include <StaticLightingTypes/StaticLightingTypesModule.h>

namespace rocks {

namespace {

// 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). HostSettings가 설정 파일을 읽기 전에
// RegisterSettings를 부른다.
class StaticLightingTypesModuleImplementation final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<StaticLightingSettings>();
    }
};

} // namespace

Result<void> RegisterStaticLightingTypesTypes(ModuleRegistration& registration) noexcept {
    return generated::StaticLightingTypes::RegisterModuleTypes(registration);
}

} // namespace rocks

// StaticLightingTypes 모듈의 진입점이다.
ROCKS_IMPLEMENT_MODULE(rocks::StaticLightingTypesModuleImplementation, StaticLightingTypes)
