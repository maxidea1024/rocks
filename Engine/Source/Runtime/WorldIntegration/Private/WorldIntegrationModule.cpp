#include <Core/Module/ModuleEntry.h>
#include <WorldIntegration/WorldIntegration.module.generated.h>
#include <WorldIntegration/WorldIntegrationSettings.h>
#include <WorldIntegration/WorldIntegrationTypes.h>

// WorldIntegration 모듈 등록이다. 시작할 일은 없고(렌더 연결은 RS 단계 — Docs/Design/EngineRuntime
// 30.6절), CVar는 HostSettings가 설정 파일을 읽기 전에 RegisterSettings로 등록한다(38.7절).
namespace rocks {

Result<void> RegisterWorldIntegrationTypes(ModuleRegistration& registration) noexcept {
    return generated::WorldIntegration::RegisterModuleTypes(registration);
}

namespace {

class WorldIntegrationModule final : public DefaultModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterWorldIntegrationSettings(context);
    }
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::WorldIntegrationModule, WorldIntegration)
