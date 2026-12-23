#include "GameFeatureSettings.h"

#include <Core/Module/ModuleEntry.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <GameFeatures/GameFeatures.module.generated.h>
#include <GameFeatures/GameFeaturesModule.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>

namespace rocks {
namespace {

// GameFeatures 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 설정과 콘솔 명령을 등록하고
// GameInstance Subsystem을 올린다. GameFeatureSubsystem은 호스트가 엔진 설정에 넣는다.
class GameFeaturesModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return detail::RegisterGameFeatureSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const GameInstanceSubsystemType types[] = {GameFeatureInstance::Type()};
        return offer_.Offer(context.Services().Find<GameInstanceSubsystemCatalog>(), "GameFeatures",
                            Span<const GameInstanceSubsystemType>(types));
    }

    void Shutdown() noexcept override {
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<GameInstanceSubsystemCatalog> offer_;
};

} // namespace

Result<void> RegisterGameFeaturesTypes(ModuleRegistration& registration) noexcept {
    return generated::GameFeatures::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::GameFeaturesModule, GameFeatures)
