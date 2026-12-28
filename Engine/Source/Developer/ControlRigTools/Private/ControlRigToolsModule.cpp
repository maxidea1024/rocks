#include <ControlRigTools/ControlRigTools.module.generated.h>
#include <ControlRigTools/ControlRigToolsModule.h>
#include <Core/Module/ModuleEntry.h>

namespace rocks {

Result<void> RegisterControlRigToolsTypes(ModuleRegistration& registration) noexcept {
    return generated::ControlRigTools::RegisterModuleTypes(registration);
}

} // namespace rocks

// 모듈 진입점이다. 모듈 수명 객체가 따로 필요 없는 모듈이다(Docs/Design/ModuleLoader 3.5절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, ControlRigTools)
