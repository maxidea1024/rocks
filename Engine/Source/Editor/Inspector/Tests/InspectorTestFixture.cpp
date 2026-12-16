#include "InspectorTestFixture.h"

#include <Base/Compiler.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::inspector_test_fixture {

Result<void> RegisterInspectorFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

} // namespace rocks::inspector_test_fixture

#endif
