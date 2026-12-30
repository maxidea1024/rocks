#include "EventSettingsTestSupport.h"

#include <AnimationTestFixtures/AnimationTestFixtures.module.generated.h>

namespace rocks::event_settings_test {

bool RegisterSettings(ModuleRegistration& modules) noexcept {
    return generated::AnimationTestFixtures::RegisterModuleTypes(modules).IsOk();
}

} // namespace rocks::event_settings_test
