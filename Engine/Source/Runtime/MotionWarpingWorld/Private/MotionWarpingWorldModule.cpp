#include "MotionWarpingSettings.h"

#include <Core/Module/ModuleEntry.h>
#include <MotionWarpingWorld/MotionWarpingWorld.module.generated.h>
#include <MotionWarpingWorld/MotionWarpingWorldModule.h>

namespace rocks {

namespace {

// MotionWarpingWorld 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절).
class MotionWarpingWorldModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterMotionWarpingSettings(context);
    }
};

} // namespace

Result<void> RegisterMotionWarpingWorldTypes(ModuleRegistration& registration) noexcept {
    return generated::MotionWarpingWorld::RegisterModuleTypes(registration);
}

} // namespace rocks

// 모듈 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::MotionWarpingWorldModule, MotionWarpingWorld)
