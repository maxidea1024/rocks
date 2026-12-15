#include "PrefabExpandTestScene.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::prefab_expand_test_support {

Result<void> RegisterExpandFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

} // namespace rocks::prefab_expand_test_support
