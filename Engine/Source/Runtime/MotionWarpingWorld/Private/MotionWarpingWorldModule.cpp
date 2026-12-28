#include <Core/Module/ModuleEntry.h>
#include <MotionWarpingWorld/MotionWarpingWorld.module.generated.h>
#include <MotionWarpingWorld/MotionWarpingWorldModule.h>

namespace rocks {

Result<void> RegisterMotionWarpingWorldTypes(ModuleRegistration& registration) noexcept {
    return generated::MotionWarpingWorld::RegisterModuleTypes(registration);
}

} // namespace rocks

// 모듈 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::ModuleImplementation, MotionWarpingWorld)
