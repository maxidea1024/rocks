#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Module/ModuleEntry.h>
#include <EnginePlume/EnginePlume.module.generated.h>
#include <EnginePlume/EnginePlumeModule.h>
#include <EnginePlume/EnginePlumePorts.h>
#include <EnginePlume/PlumeChannelSubsystem.h>
#include <EnginePlume/PlumeCollectionSubsystem.h>
#include <EnginePlume/PlumeWorldSubsystem.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

#include "EnginePlumeLog.h"
#include "EnginePlumeVariables.h"

// EnginePlume 모듈 수명 객체와 타입 등록이다(Docs/Design/Plume/08-Simulation/
// 08.22-Pu5hWorldAndComponent.ko.md 8.22.3·8.22.12절). 리플렉션 타입(EffectComponent 등)은 엔진의
// 모듈 타입 등록기가 등록하고, 시작 때 PlumeWorldSubsystem을 World catalog에 올린다(EngineRuntime
// 40장 ERD135 — 이 모듈을 링크하지 않는 전용 서버 호스트에는 subsystem이 없다, PUD159). 시작은
// subsystem을 올리기 전에 Plume 포트(CameraPort 등)를 엔진 포트로 등록한다(Docs/Design/Plume/
// 09-DataPorts/09.17-Pu8gEngineObjectPorts.ko.md 9.17.2절 — PUD327).
namespace rocks {

namespace {

class EnginePlumeModule final : public ModuleImplementation {
public:
    // CVar(plume.debug_draw.enabled — 09.19-Pu8g2DebugDrawPort.ko.md 9.19.9절)는 HostSettings가
    // 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다.
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return engine_plume_variables::Register(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        if (auto ports = RegisterEnginePlumePorts(); !ports) {
            Log::Error(LogEnginePlume, "EnginePlume could not register its Plume ports ({Error})",
                       ErrorCodeName(ports.Error()));
            return ports;
        }

        static const WorldSubsystemType types[] = {PlumeChannelSubsystem::Type(),
                                                   PlumeCollectionSubsystem::Type(),
                                                   PlumeWorldSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "EnginePlume",
                            Span<const WorldSubsystemType>(types));
    }

    // subsystem 등록(catalog offer)만 거둔다. Plume 포트 등록은 풀지 않는다: Plume 포트 등록표에는
    // 해제가 없고(엔진 포트는 프로세스 끝까지 — 09.11-Pu8eCurvePorts.ko.md 9.11.7절), 공유
    // 라이브러리도 내린 뒤 해제하지 않는다(ModuleLoader MD9). "Startup의 등록은 Shutdown이 모두
    // 해제한다" 규칙의 예외라 실행 중 명시 해제(SupportsUnload)를 받지 않는다.
    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

    bool SupportsUnload() const noexcept override {
        return false;
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterEnginePlumeTypes(ModuleRegistration& registration) noexcept {
    return generated::EnginePlume::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::EnginePlumeModule, EnginePlume)
