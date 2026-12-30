#include "PrefabResolveTestScene.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::prefab_resolve_test_support {

Result<void> RegisterResolveFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

} // namespace rocks::prefab_resolve_test_support
