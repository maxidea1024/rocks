#include <Core/Diagnostics/Log.h>
#include <Core/Lifetime/ModuleLease.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <ScriptRuntime/ScriptClock.h>
#include <ScriptRuntime/ScriptRuntime.module.generated.h>
#include <ScriptRuntime/ScriptTrace.h>
#include <TraceCapture/TraceSession.h>

// ScriptRuntime 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작이 실행 중인 trace 세션에
// script 채널·형을 올린다(Docs/Design/ScriptRuntime/16-EI3g.ko.md 20.6절 g3-D6 — EngineAudio·
// RenderBase와 같은 규칙).
namespace rocks {

namespace {

inline constexpr LogCategory LogScriptRuntimeModule{"ScriptRuntimeModule"};

class ScriptRuntimeModule final : public DefaultModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        TraceSession* session = context.Services().Find<TraceSession>();
        if (session == nullptr || !session->IsRunning()) {
            return Result<void>::Success();
        }

        if (auto registered = RegisterScriptTraceTypes(*session); !registered) {
            Log::Warning(LogScriptRuntimeModule,
                         "Script trace types could not be registered: {Error}",
                         ErrorCodeName(registered.Error()));
            return Result<void>::Success();
        }

        // 등록한 동안 모듈 lease를 쥔다(채널·형 객체가 이 모듈의 정적 데이터다).
        session_ = session;
        lease_ = context.Lease();
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (session_ != nullptr && session_->IsRunning()) {
            if (auto unregistered = UnregisterScriptTraceTypes(*session_); !unregistered) {
                Log::Warning(LogScriptRuntimeModule,
                             "Script trace types could not be unregistered: {Error}",
                             ErrorCodeName(unregistered.Error()));
            }
        }

        session_ = nullptr;
        lease_.Reset();
    }

private:
    TraceSession* session_ = nullptr;
    ModuleLease lease_;
};

} // namespace

Result<void> RegisterScriptRuntimeTypes(ModuleRegistration& registration) noexcept {
    return generated::ScriptRuntime::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ScriptRuntimeModule, ScriptRuntime)
