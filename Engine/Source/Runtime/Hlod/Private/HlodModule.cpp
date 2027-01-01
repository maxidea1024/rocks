#include <Core/Module/ModuleEntry.h>
#include <Hlod/Hlod.module.generated.h>
#include <Hlod/HlodModule.h>

// Hlod 모듈의 진입점이다(Docs/Design/Hlod 1.6절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Hlod)

namespace rocks {

Result<void> RegisterHlodTypes(ModuleRegistration& registration) noexcept {
    return generated::Hlod::RegisterModuleTypes(registration);
}

} // namespace rocks
