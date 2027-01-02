#include "PrefabInstanceTestScene.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::prefab_instance_test_support {

Result<void> RegisterInstanceFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

} // namespace rocks::prefab_instance_test_support
