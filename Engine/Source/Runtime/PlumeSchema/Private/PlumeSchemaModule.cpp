#include <Core/Module/ModuleEntry.h>
#include <PlumeSchema/PlumeSchema.module.generated.h>
#include <PlumeSchema/PlumeSchemaModule.h>

// PlumeSchema 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다(도메인 등록은
// PlumeSchemaCatalog를 쓰는 쪽이 한다).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, PlumeSchema)

namespace rocks {

Result<void> RegisterPlumeSchemaTypes(ModuleRegistration& registration) noexcept {
    return generated::PlumeSchema::RegisterModuleTypes(registration);
}

} // namespace rocks
