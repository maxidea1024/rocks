#include <Core/Diagnostics/Log.h>
#include <Core/Error.h>
#include <Core/Memory/SystemAllocator.h>
#include <Core/Memory/UniquePtr.h>
#include <Core/Module/ModuleEntry.h>
#include <Core/Move.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ScriptGame/ScriptBridgeCatalog.h>
#include <ScriptGame/ScriptGameSubsystem.h>
#include "ScriptGameLog.h"

namespace rocks {

namespace {

// ScriptGame 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). `script.*` CVar는 HostSettings가
// 설정 파일을 읽기 전에 모든 모듈의 RegisterSettings를 부를 때 등록한다(34장 e-D5).
// 시작할 때 플러그인 bridge 목록을 호스트 서비스로 올린다(59장). ScriptGame에 의존하는 모듈은 이
// 뒤에 시작하고 먼저 내려간다.
class ScriptGameModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterScriptGameSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto catalog = UniquePtr<ScriptBridgeCatalog>::TryMake(allocator_, allocator_);
        if (!catalog) {
            return Result<void>::Failure(catalog.Error());
        }

        if (auto registered = context.Services().Register(*catalog.Value()); !registered) {
            Log::Error(LogScriptGame,
                       "The script bridge catalog could not be offered as a host service: {Error}",
                       ErrorCodeName(registered.Error()));
            return registered;
        }

        services_ = &context.Services();
        catalog_ = Move(catalog.Value());
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (!catalog_) {
            return;
        }

        if (!services_->Unregister(*catalog_)) {
            Log::Warning(LogScriptGame, "The script bridge catalog was not the registered host "
                                        "service at shutdown");
        }

        catalog_.Reset();
        services_ = nullptr;
    }

private:
    // 목록의 할당자다(모듈 수명).
    SystemAllocator allocator_;
    // 목록을 올린 서비스 표다(로더 수명).
    HostServices* services_ = nullptr;
    UniquePtr<ScriptBridgeCatalog> catalog_;
};

} // namespace

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ScriptGameModule, ScriptGame)
