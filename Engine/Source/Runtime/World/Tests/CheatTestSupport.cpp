#include "CheatTestSupport.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::test::cheat_test_support {

Result<void> RegisterCheatFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

} // namespace rocks::test::cheat_test_support
