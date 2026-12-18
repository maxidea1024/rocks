#include <Core/Module/ModuleEntry.h>
#include <StateTree/StateTree.module.generated.h>
#include <StateTree/StateTreeModule.h>

// StateTree 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, StateTree)

namespace rocks {

Result<void> RegisterStateTreeTypes(ModuleRegistration& registration) noexcept {
    return generated::StateTree::RegisterModuleTypes(registration);
}

} // namespace rocks
