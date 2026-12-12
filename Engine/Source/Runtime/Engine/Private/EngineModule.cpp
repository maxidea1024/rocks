#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <Engine/EngineLog.h>
#include <Engine/PendingWorkRegistry.h>
#include <Engine/SplashSettings.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>

// Engine 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). HostSettings가 설정 파일을 읽기 전에
// 모든 모듈의 RegisterSettings를 부를 때 `ui.splash.*`를 등록하고(Docs/Design/SplashScreen 10절),
// 엔진 묶음 수명 동안 대기 작업 등록소를 로더 호스트 서비스로 올린다(Docs/Design/ProgressReporting
// 8장 — 같은 로더의 Engine·호스트가 모두 이 등록소 하나를 쓴다).
namespace rocks {

namespace {

class EngineModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterSplashSettings(context);
    }

    // 등록소를 만들어 서비스로 올린다. 등록소를 쓰는 엔진 묶음 모듈은 Engine 모듈에 의존하므로 이
    // 뒤에 시작해 Startup에서 찾는다. 소유 스레드는 로더 스레드(Startup을 부른 스레드)다.
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto registry = UniquePtr<PendingWorkRegistry>::TryMake(allocator_, allocator_);
        if (!registry) {
            Log::Error(LogEngine, "The pending work registry could not be created: {Error}",
                       ErrorCodeName(registry.Error()));
            return Result<void>::Failure(registry.Error());
        }

        if (auto registered = context.Services().Register(*registry.Value()); !registered) {
            Log::Error(LogEngine,
                       "The pending work registry could not be offered as a host service: "
                       "{Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        services_ = &context.Services();
        pendingWork_ = Move(registry.Value());
        return Result<void>::Success();
    }

    // 엔진 묶음의 다른 모듈이 모두 내려간 뒤(그 Shutdown이 source를 뗐다) 서비스를 떼고 등록소를
    // 파괴한다. 남은 등록은 등록소 소멸이 Warning으로 알린다.
    void Shutdown() noexcept override {
        if (!pendingWork_) {
            return;
        }

        (void)services_->Unregister(*pendingWork_);
        pendingWork_->Shutdown();
        pendingWork_.Reset();
        services_ = nullptr;
    }

private:
    // 등록소의 등록 목록·진행 문구 할당자다(모듈 수명).
    SystemAllocator allocator_;
    // 등록소를 올린 서비스 표다(로더 수명).
    HostServices* services_ = nullptr;
    UniquePtr<PendingWorkRegistry> pendingWork_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::EngineModule, Engine)
