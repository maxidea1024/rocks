#include <Core/Module/ModuleEntry.h>
#include <MotionWarping/MotionWarping.module.generated.h>
#include <MotionWarping/MotionWarpingModule.h>

namespace rocks {
namespace {

// MotionWarping 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). 올라가 있는 동안 구간 설정의
// 규칙을 애니메이션의 검증에 넣어 둔다.
class MotionWarpingModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        (void)context;
        return RegisterMotionWarpSettingsRules();
    }

    void Shutdown() noexcept override {
        UnregisterMotionWarpSettingsRules();
    }
};

} // namespace

Result<void> RegisterMotionWarpingTypes(ModuleRegistration& registration) noexcept {
    return generated::MotionWarping::RegisterModuleTypes(registration);
}

} // namespace rocks

// 모듈 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::MotionWarpingModule, MotionWarping)
