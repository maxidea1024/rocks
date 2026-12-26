#include <AbilityFeatures/AbilityFeatures.module.generated.h>
#include <AbilityFeatures/AbilityFeaturesModule.h>
#include <Core/Module/ModuleEntry.h>

namespace rocks {

Result<void> RegisterAbilityFeaturesTypes(ModuleRegistration& registration) noexcept {
    return generated::AbilityFeatures::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, AbilityFeatures)
