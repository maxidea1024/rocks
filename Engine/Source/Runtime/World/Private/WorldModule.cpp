#include "Debug/DebugTextSettings.h"
#include "Navigation/AvoidanceSettingsRegistration.h"

#include <Config/ConfigContext.h>
#include <Core/Diagnostics/Log.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/Camera/Lens/CinematicCameraSettings.generated.h>
#include <World/Camera/Lens/CinematicCameraSettings.h>
#include <World/Camera/NearClipPlane.h>
#include <World/CheatSystem.h>
#include <World/Debug/DebugTextSubsystem.h>
#include <World/Debug/LineBatchSubsystem.h>
#include <World/Navigation/AvoidanceManager.h>
#include <World/Navigation/AvoidanceSettings.generated.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldBoundsSettings.h>
#include <World/WorldClassesSettings.generated.h>
#include <World/WorldClassesSettings.h>
#include <World/WorldSubsystemCatalog.h>

ROCKS_DEFINE_HOST_SERVICE(rocks::WorldSubsystemCatalog)

namespace rocks {

namespace {

// World 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 시작 때 World Subsystem catalog를
// 만들어 호스트 서비스로 올리고 디버그 선 World Subsystem을 올린다(Docs/Design/EngineRuntime 40장
// ERD135 — World에 의존하는 엔진 모듈은 이 뒤에 시작해 Startup에서 catalog를 찾는다). 시네마틱
// 카메라 프리셋 설정(Docs/Design/EngineRuntime 37.11.2절)은 HostSettings가 설정 파일을 읽기 전에
// 모든 모듈의 RegisterSettings를 부를 때 등록한다. 프로젝트 WorldSettings 클래스 설정(Docs/Design/
// WorldSettings 2.2절)도 여기서 등록한다.
class WorldModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        if (Result<void> camera = context.RegisterSettings<CinematicCameraSettings>(); !camera) {
            return camera;
        }

        if (Result<void> classes = context.RegisterSettings<WorldClassesSettings>(); !classes) {
            return classes;
        }

        // 월드 경계 판정 CVar(Docs/Design/WorldSettings 3.4.4절).
        if (Result<void> bounds = RegisterWorldBoundsSettings(context); !bounds) {
            return bounds;
        }

        // 전역 원근 near clip CVar(Docs/Design/EngineRuntime 37.14절).
        if (Result<void> nearClip = RegisterCameraSettings(context); !nearClip) {
            return nearClip;
        }

        // 디버그 글자 상한 CVar(Docs/Design/EngineRuntime 45.2절).
        if (Result<void> texts = RegisterDebugTextSettings(context); !texts) {
            return texts;
        }

        // RVO 회피 설정·CVar(Docs/Design/AiRuntime 10.7절).
        return RegisterAvoidanceSettings(context);
    }

    // catalog를 만들어 서비스로 올린다. 소유 스레드는 로더 스레드(Startup을 부른 스레드)다.
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto catalog = UniquePtr<WorldSubsystemCatalog>::TryMake(allocator_, allocator_);
        if (!catalog) {
            Log::Error(LogSubsystemCatalog,
                       "The World subsystem catalog could not be created: {Error}",
                       ErrorCodeName(catalog.Error()));
            return Result<void>::Failure(catalog.Error());
        }

        if (auto registered = context.Services().Register(*catalog.Value()); !registered) {
            Log::Error(LogSubsystemCatalog,
                       "The World subsystem catalog could not be offered as a host service: "
                       "{Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        static const WorldSubsystemType types[] = {LineBatchSubsystem::Type(),
                                                   DebugTextSubsystem::Type(),
                                                   AvoidanceManager::Type(), CheatSystem::Type()};
        if (auto offered =
                offer_.Offer(catalog.Value().Get(), "World", Span<const WorldSubsystemType>(types));
            !offered) {
            (void)context.Services().Unregister(*catalog.Value());
            return offered;
        }

        services_ = &context.Services();
        catalog_ = Move(catalog.Value());
        return Result<void>::Success();
    }

    // World에 의존하는 모듈이 모두 내려간 뒤(그 Shutdown이 자기 설명을 뺐다) 서비스를 떼고
    // catalog를 파괴한다. 남은 등록은 catalog 소멸이 Warning으로 알린다.
    void Shutdown() noexcept override {
        if (!catalog_) {
            return;
        }

        offer_.Withdraw();
        if (!services_->Unregister(*catalog_)) {
            Log::Warning(LogSubsystemCatalog,
                         "The World subsystem catalog was not the registered host service at "
                         "shutdown");
        }

        catalog_.Reset();
        services_ = nullptr;
    }

private:
    // catalog의 등록 목록·owner 문자열 할당자다(모듈 수명).
    SystemAllocator allocator_;
    // catalog를 올린 서비스 표다(로더 수명).
    HostServices* services_ = nullptr;
    UniquePtr<WorldSubsystemCatalog> catalog_;
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::WorldModule, World)
