#include "WorldSaveRestoreTestSupport.h"

#include <SaveGameTestFixtures/SaveGameTestFixtures.module.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::world_save_test {

Result<void> RegisterFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

Result<void> RegisterRestoreTypes(ModuleRegistration& modules) noexcept {
    if (auto registered = generated::SaveGameTestFixtures::RegisterModuleTypes(modules);
        !registered) {
        return registered;
    }

    return RegisterFixtureTypes(modules);
}

} // namespace rocks::world_save_test
