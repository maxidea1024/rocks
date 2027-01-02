#include <Attenuation/Attenuation.module.generated.h>
#include <Attenuation/AttenuationModule.h>
#include <Core/Module/ModuleEntry.h>

namespace rocks {

Result<void> RegisterAttenuationTypes(ModuleRegistration& registration) noexcept {
    return generated::Attenuation::RegisterModuleTypes(registration);
}

} // namespace rocks

// Attenuation 모듈의 진입점이다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Attenuation)
