#include <Core/Module/ModuleEntry.h>
#include <Prefab/Prefab.module.generated.h>
#include <Prefab/PrefabModule.h>

// Prefab 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Prefab)

namespace rocks {

Result<void> RegisterPrefabTypes(ModuleRegistration& registration) noexcept {
    return generated::Prefab::RegisterModuleTypes(registration);
}

} // namespace rocks
