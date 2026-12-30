#include <Core/Module/ModuleEntry.h>
#include <StaticLighting/StaticLighting.module.generated.h>
#include <StaticLighting/StaticLightingModule.h>

// StaticLighting 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, StaticLighting)

namespace rocks {

Result<void> RegisterStaticLightingTypes(ModuleRegistration& registration) noexcept {
    return generated::StaticLighting::RegisterModuleTypes(registration);
}

} // namespace rocks
