#include <Core/Error.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <PlumeMousePositionSample/MousePositionPortRegistration.h>

// PlumeMousePositionSample 모듈 수명 객체다(Docs/Design/Plume/09-DataPorts/
// 09.23-Pu8hExternalPortAndIssues.ko.md 9.23.4절 "등록"). 리플렉션 타입(MousePositionPort)은 모듈
// 진입점이 먼저 등록하고, 시작이 그 class를 Plume 엔진 모듈 포트로 등록한다.
namespace rocks {

namespace {

class PlumeMousePositionSampleModule final : public ModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        (void)context;
        auto type = RegisterPlumeMousePositionPort();
        return type ? Result<void>::Success() : Result<void>::Failure(type.Error());
    }

    // Plume 포트 등록표에는 해제가 없어(엔진 포트는 프로세스 끝까지) 거둘 것이 없다.
    void Shutdown() noexcept override {
    }

    // 등록을 풀 수 없으므로 실행 중 명시 해제를 받지 않는다(EnginePlume과 같은 예외 — ModuleLoader
    // MD10).
    bool SupportsUnload() const noexcept override {
        return false;
    }
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::PlumeMousePositionSampleModule, PlumeMousePositionSample)
