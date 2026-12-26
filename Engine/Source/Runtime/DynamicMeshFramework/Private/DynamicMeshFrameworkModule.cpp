#include <Core/Module/ModuleEntry.h>
#include <DynamicMeshFramework/DynamicMeshFramework.module.generated.h>
#include <DynamicMeshFramework/DynamicMeshFrameworkModule.h>

namespace rocks {

Result<void> RegisterDynamicMeshFrameworkTypes(ModuleRegistration& registration) noexcept {
    return generated::DynamicMeshFramework::RegisterModuleTypes(registration);
}

} // namespace rocks

// DynamicMeshFramework 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, DynamicMeshFramework)
