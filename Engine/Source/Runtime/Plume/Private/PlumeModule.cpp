#include <Core/Module/ModuleEntry.h>
#include <Plume/Plume.module.generated.h>
#include <Plume/PlumeModule.h>

// Plume 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다(타입 등록표의 내장
// 타입은 상수 표다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, Plume)

namespace rocks {

Result<void> RegisterPlumeTypes(ModuleRegistration& registration) noexcept {
    return generated::Plume::RegisterModuleTypes(registration);
}

} // namespace rocks
