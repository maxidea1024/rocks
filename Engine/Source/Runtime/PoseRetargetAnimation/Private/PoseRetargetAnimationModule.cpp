#include "PoseRetargetAnimationSettings.h"
#include "PoseRetargetDebugSubsystem.h"

#include <AnimationGraph/AnimationNodeRegistry.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <PoseRetargetAnimation/PoseRetargetAnimation.module.generated.h>
#include <PoseRetargetAnimation/PoseRetargetAnimationModule.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// 모듈이 올라와 있는 동안 Pose Retarget 노드와 디버그 표시를 등록해 둔다(Docs/Design/ModuleLoader
// 3.2절). 노드를 쓰는 그래프 자료가 남아 있으면 자료가 쥔 lease가 모듈을 붙잡는다.
class PoseRetargetAnimationModuleImplementation final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterPoseRetargetAnimationSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        auto registered =
            EngineAnimationNodes().Register(PoseRetargetAnimationNodeType(), context.Lease());
        if (!registered) {
            return Result<void>::Failure(registered.Error());
        }

        node_ = registered.Value();
        static const WorldSubsystemType types[] = {PoseRetargetDebugSubsystem::Type()};
        auto offered = offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(),
                                    "PoseRetargetAnimation", Span<const WorldSubsystemType>(types));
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

Result<void> RegisterPoseRetargetAnimationTypes(ModuleRegistration& registration) noexcept {
    return generated::PoseRetargetAnimation::RegisterModuleTypes(registration);
}

} // namespace rocks

// PoseRetargetAnimation 모듈의 진입점이다.
ROCKS_IMPLEMENT_MODULE(rocks::PoseRetargetAnimationModuleImplementation, PoseRetargetAnimation)
