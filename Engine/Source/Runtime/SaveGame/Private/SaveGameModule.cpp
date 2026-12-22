#include <Core/Module/ModuleEntry.h>
#include <SaveGame/SaveGame.module.generated.h>
#include <SaveGame/SaveGameModule.h>

ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, SaveGame)

namespace rocks {

Result<void> RegisterSaveGameTypes(ModuleRegistration& registration) noexcept {
    return generated::SaveGame::RegisterModuleTypes(registration);
}

} // namespace rocks
