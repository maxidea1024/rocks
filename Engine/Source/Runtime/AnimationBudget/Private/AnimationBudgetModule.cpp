#include "AnimationBudgetSettings.h"

#include <AnimationBudget/AnimationBudget.module.generated.h>
#include <AnimationBudget/AnimationBudgetModule.h>
#include <AnimationBudget/AnimationBudgetSubsystem.h>
#include <Core/Module/ModuleEntry.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {

namespace {

// AnimationBudget 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). AnimationBudgetSubsystem을
// World catalog에 올린다.
class AnimationBudgetModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return RegisterAnimationBudgetSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const WorldSubsystemType types[] = {AnimationBudgetSubsystem::Type()};
        return offer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "AnimationBudget",
                            Span<const WorldSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<WorldSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterAnimationBudgetTypes(ModuleRegistration& registration) noexcept {
    return generated::AnimationBudget::RegisterModuleTypes(registration);
}

} // namespace rocks

// 모듈 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::AnimationBudgetModule, AnimationBudget)
