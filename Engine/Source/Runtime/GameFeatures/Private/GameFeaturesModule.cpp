#include "GameFeatureSettings.h"

#include <Core/Module/ModuleEntry.h>
#include <GameFeatures/GameFeatures.module.generated.h>
#include <GameFeatures/GameFeaturesModule.h>

namespace rocks {
namespace {

// GameFeatures 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.2절). 설정과 콘솔 명령을 등록한다.
// Subsystem은 호스트가 엔진 설정에 넣는다.
class GameFeaturesModule final : public ModuleImplementation {
public:
    static Result<void> RegisterSettings(config::ConfigContext& context) noexcept {
        return detail::RegisterGameFeatureSettings(context);
    }
};

} // namespace

Result<void> RegisterGameFeaturesTypes(ModuleRegistration& registration) noexcept {
    return generated::GameFeatures::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::GameFeaturesModule, GameFeatures)
