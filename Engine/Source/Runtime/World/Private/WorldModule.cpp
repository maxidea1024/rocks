#include <Config/ConfigContext.h>
#include <Core/Module/ModuleEntry.h>
#include <World/Camera/Lens/CinematicCameraSettings.generated.h>
#include <World/Camera/Lens/CinematicCameraSettings.h>

namespace rocks {

namespace {

// World 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 시작할 일은 없고, 시네마틱 카메라
// 프리셋 설정(Docs/Design/EngineRuntime 37.11.2절)은 HostSettings가 설정 파일을 읽기 전에 모든
// 모듈의 RegisterSettings를 부를 때 등록한다.
class WorldModule final : public DefaultModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return context.RegisterSettings<CinematicCameraSettings>();
    }
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::WorldModule, World)
