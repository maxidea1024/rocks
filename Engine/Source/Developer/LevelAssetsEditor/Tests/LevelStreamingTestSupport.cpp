#include "LevelStreamingTestSupport.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::level_streaming_test {

bool RegisterFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
}

} // namespace rocks::level_streaming_test
