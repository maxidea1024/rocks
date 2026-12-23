#include "StreamingWorldTestSupport.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::streaming_world_test {

bool RegisterFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
}

} // namespace rocks::streaming_world_test
