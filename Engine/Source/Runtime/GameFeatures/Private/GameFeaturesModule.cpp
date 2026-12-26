#include "GameFeatureSettings.h"

#include <Core/Module/ModuleEntry.h>
#include <GameFeatures/GameFeatureInstance.h>
#include <GameFeatures/GameFeatureScriptSubsystem.h>
#include <GameFeatures/GameFeatures.module.generated.h>
#include <GameFeatures/GameFeaturesModule.h>
#include <Gameplay/GameInstanceSubsystemCatalog.h>
#include <ModuleLoader/HostServices.h>
#include <ModuleLoader/ModuleStartContext.h>
#include <World/SubsystemCatalogOffer.h>
#include <World/WorldSubsystemCatalog.h>

namespace rocks {
namespace {

// GameFeatures 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 설정과 콘솔 명령을 등록하고
// GameInstance·World Subsystem을 올린다. GameFeatureSubsystem은 호스트가 엔진 설정에 넣는다.
class GameFeaturesModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return detail::RegisterGameFeatureSettings(context);
    }

    Result<void> Startup(ModuleStartContext& context) noexcept override {
        static const GameInstanceSubsystemType types[] = {GameFeatureInstance::Type()};
        if (auto offered =
                offer_.Offer(context.Services().Find<GameInstanceSubsystemCatalog>(),
                             "GameFeatures", Span<const GameInstanceSubsystemType>(types));
            !offered) {
            return offered;
        }

        static const WorldSubsystemType worldTypes[] = {GameFeatureScriptSubsystem::Type()};
        return worldOffer_.Offer(context.Services().Find<WorldSubsystemCatalog>(), "GameFeatures",
                                 Span<const WorldSubsystemType>(worldTypes));
    }

    void Shutdown() noexcept override {
        worldOffer_.Withdraw();
        offer_.Withdraw();
    }

private:
    SubsystemCatalogOffer<GameInstanceSubsystemCatalog> offer_;
    SubsystemCatalogOffer<WorldSubsystemCatalog> worldOffer_;
};

} // namespace

Result<void> RegisterGameFeaturesTypes(ModuleRegistration& registration) noexcept {
    return generated::GameFeatures::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::GameFeaturesModule, GameFeatures)
