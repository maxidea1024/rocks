#include "ScriptSaveTestSupport.h"

#include <SaveGame/SaveGame.module.generated.h>
#include <SaveGameTestFixtures/SaveGameTestFixtures.module.generated.h>

namespace rocks::script_save_test {

Result<void> RegisterFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::SaveGameTestFixtures::RegisterModuleTypes(modules);
}

Result<void> RegisterSaveTypes(ModuleRegistration& modules) noexcept {
    return generated::SaveGame::RegisterModuleTypes(modules);
}

} // namespace rocks::script_save_test
