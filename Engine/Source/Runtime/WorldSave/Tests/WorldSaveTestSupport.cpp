#include "WorldSaveTestSupport.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::world_save_test {

Result<void> RegisterFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

} // namespace rocks::world_save_test
