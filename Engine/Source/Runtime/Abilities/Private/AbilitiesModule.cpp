#include <Abilities/Abilities.module.generated.h>
#include <Abilities/AbilitiesModule.h>
#include <Core/Module/ModuleEntry.h>

// Abilities 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Abilities)

namespace rocks {

Result<void> RegisterAbilitiesTypes(ModuleRegistration& registration) noexcept {
    return generated::Abilities::RegisterModuleTypes(registration);
}

} // namespace rocks
