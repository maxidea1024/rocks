#include <Core/Module/ModuleEntry.h>
#include <StaticLightingTypes/StaticLightingTypes.module.generated.h>
#include <StaticLightingTypes/StaticLightingTypesModule.h>

// StaticLightingTypes 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, StaticLightingTypes)

namespace rocks {

Result<void> RegisterStaticLightingTypesTypes(ModuleRegistration& registration) noexcept {
    return generated::StaticLightingTypes::RegisterModuleTypes(registration);
}

} // namespace rocks
