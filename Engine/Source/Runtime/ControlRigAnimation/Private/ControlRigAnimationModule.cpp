#include "ControlRigAnimationSettings.h"
#include "ControlRigDebugSubsystem.h"
#include "ControlRigDriverSubsystem.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <ControlRigAnimation/ControlRigAnimation.module.generated.h>
#include <ControlRigAnimation/ControlRigAnimationModule.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// 모듈이 올라와 있는 동안 Control Rig 노드와 디버그 표시를 등록해 둔다(Docs/Design/ModuleLoader
// 3.2절). 노드를 쓰는 그래프 자료가 남아 있으면 자료가 쥔 lease가 모듈을 붙잡는다.
class ControlRigAnimationModuleImplementation final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterControlRigAnimationSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto registered =
            EngineAnimationNodes().Register(ControlRigAnimationNodeType(), context.Lease());
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        node_ = registered.Value();
        static const WorldSubsystemType types[] = {ControlRigDebugSubsystem::Type(),
                                                   ControlRigDriverSubsystem::Type()};
        auto offered = offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(),
                                    "ControlRigAnimation", Span<const WorldSubsystemType>(types));
        if (!offered) {
            Shutdown();
        }

        return offered;
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
        (void)EngineAnimationNodes().Unregister(node_);
        node_ = 0;
    }

private:
    uint64 node_ = 0;
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterControlRigAnimationTypes(ModuleRegistration& registration) noexcept {
    return generated::ControlRigAnimation::RegisterModuleTypes(registration);
}

} // namespace rocks

// ControlRigAnimation 모듈의 진입점이다.
ROCKS_IMPLEMENT_MODULE(rocks::ControlRigAnimationModuleImplementation, ControlRigAnimation)
