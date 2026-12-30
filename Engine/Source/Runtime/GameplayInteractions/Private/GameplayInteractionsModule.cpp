#include <Core/Module/ModuleEntry.h>
#include <GameplayInteractions/GameplayInteractions.module.generated.h>
#include <GameplayInteractions/GameplayInteractionsModule.h>

namespace rocks {

Result<void> RegisterGameplayInteractionsTypes(ModuleRegistration& registration) noexcept {
    return generated::GameplayInteractions::RegisterModuleTypes(registration);
}

} // namespace rocks

// GameplayInteractions 모듈의 진입점이다(Docs/Design/ModuleLoader 3.2절).
ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, GameplayInteractions)
