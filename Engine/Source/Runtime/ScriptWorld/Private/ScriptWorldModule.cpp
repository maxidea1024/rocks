#include <Core/Module/ModuleEntry.h>
#include <ScriptWorld/ScriptWorld.module.generated.h>
#include <ScriptWorld/ScriptWorldModule.h>

// ScriptWorld 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ScriptWorld)

namespace rocks {

Result<void> RegisterScriptWorldTypes(ModuleRegistration& registration) noexcept {
    return generated::ScriptWorld::RegisterModuleTypes(registration);
}

} // namespace rocks
