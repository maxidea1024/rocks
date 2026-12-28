#include <Core/Module/ModuleEntry.h>
#include <IkRig/IkRig.module.generated.h>
#include <IkRig/IkRigModule.h>

namespace rocks {

Result<void> RegisterIkRigTypes(ModuleRegistration& registration) noexcept {
    return generated::IkRig::RegisterModuleTypes(registration);
}

} // namespace rocks

// 모듈 진입점이다. 모듈 수명 객체가 따로 필요 없는 모듈이다(Docs/Design/ModuleLoader 3.5절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, IkRig)
