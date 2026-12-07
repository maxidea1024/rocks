#include <Core/Module/ModuleEntry.h>
#include <WorldBody/WorldBody.module.generated.h>
#include <WorldBody/WorldBodyModule.h>

// WorldBody 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, WorldBody)

namespace rocks {

Result<void> RegisterWorldBodyTypes(ModuleRegistration& registration) noexcept {
    return generated::WorldBody::RegisterModuleTypes(registration);
}

} // namespace rocks
