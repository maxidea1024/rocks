#include "PackedArrayTestSupport.h"

#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

namespace packed_array_fixture {

bool RegisterReflectionFixtures(ModuleRegistration& registration) noexcept {
    return static_cast<bool>(generated::ReflectionTestFixtures::RegisterModuleTypes(registration));
}

} // namespace packed_array_fixture
