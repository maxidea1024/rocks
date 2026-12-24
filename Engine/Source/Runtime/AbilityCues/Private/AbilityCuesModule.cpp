#include <AbilityCues/AbilityCues.module.generated.h>
#include <AbilityCues/AbilityCuesModule.h>
#include <Core/Module/ModuleEntry.h>

namespace rocks {

Result<void> RegisterAbilityCuesTypes(ModuleRegistration& registration) noexcept {
    return generated::AbilityCues::RegisterModuleTypes(registration);
}

} // namespace rocks

// AbilityCues 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, AbilityCues)
