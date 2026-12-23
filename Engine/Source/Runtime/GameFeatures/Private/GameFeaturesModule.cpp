#include <Core/Module/ModuleEntry.h>
#include <GameFeatures/GameFeatures.module.generated.h>
#include <GameFeatures/GameFeaturesModule.h>

namespace rocks {

Result<void> RegisterGameFeaturesTypes(ModuleRegistration& registration) noexcept {
    return generated::GameFeatures::RegisterModuleTypes(registration);
}

} // namespace rocks

// GameFeatures 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, GameFeatures)
