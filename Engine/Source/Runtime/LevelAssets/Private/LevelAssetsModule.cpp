#include <Core/Module/ModuleEntry.h>
#include <LevelAssets/LevelAssets.module.generated.h>
#include <LevelAssets/LevelAssetsModule.h>

// LevelAssets 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작할 일이 없다.
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, LevelAssets)

namespace rocks {

Result<void> RegisterLevelAssetsTypes(ModuleRegistration& registration) noexcept {
    return generated::LevelAssets::RegisterModuleTypes(registration);
}

} // namespace rocks
