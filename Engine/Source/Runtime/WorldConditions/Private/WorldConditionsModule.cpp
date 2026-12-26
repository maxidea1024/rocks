#include <Core/Module/ModuleEntry.h>
#include <WorldConditions/WorldConditions.module.generated.h>
#include <WorldConditions/WorldConditionsModule.h>

namespace rocks {

Result<void> RegisterWorldConditionsTypes(ModuleRegistration& registration) noexcept {
    return generated::WorldConditions::RegisterModuleTypes(registration);
}

} // namespace rocks

// WorldConditions 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, WorldConditions)
