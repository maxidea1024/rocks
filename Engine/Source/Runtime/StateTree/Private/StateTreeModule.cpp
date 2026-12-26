#include "StateTreeLog.h"

#include <Core/Lifetime/ModuleLease.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <StateTree/Debugger/StateTreeTraceLayout.h>
#include <StateTree/StateTree.module.generated.h>
#include <StateTree/StateTreeModule.h>
#include <TraceCapture/TraceSession.h>

// StateTree 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절). 시작이 실행 중인 trace 세션에
// `state_tree` 채널 둘과 형을 올린다(Docs/Design/StateTree 14.5절 — ScriptRuntime과 같은 규칙).
namespace rocks {

namespace {

class StateTreeModule final : public DefaultModuleImplementation {
public:
    Result<void> Startup(ModuleStartContext& context) noexcept override {
        TraceSession* const session = context.Services().Find<TraceSession>();
        if (session == nullptr || !session->IsRunning()) {
            return Result<void>::Success();
        }

        // 기록은 진단 기능이라 등록하지 못해도 모듈은 시작한다.
        if (auto registered = RegisterStateTreeTraceTypes(*session); !registered) {
            Log::Warning(LogStateTree, "State Tree trace types could not be registered: {Error}",
                         ErrorCodeName(registered.Error()));
            return Result<void>::Success();
        }

        // 채널과 형 객체가 이 모듈의 정적 데이터이므로 등록한 동안 모듈을 붙잡는다.
        session_ = session;
        lease_ = context.Lease();
        return Result<void>::Success();
    }

    void Shutdown() noexcept override {
        if (session_ != nullptr && session_->IsRunning()) {
            if (auto removed = UnregisterStateTreeTraceTypes(*session_); !removed) {
                Log::Warning(LogStateTree,
                             "State Tree trace types could not be unregistered: {Error}",
                             ErrorCodeName(removed.Error()));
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

Result<void> RegisterStateTreeTypes(ModuleRegistration& registration) noexcept {
    return generated::StateTree::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::StateTreeModule, StateTree)
