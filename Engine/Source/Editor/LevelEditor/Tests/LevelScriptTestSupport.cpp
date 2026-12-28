#include "LevelScriptTestSupport.h"

#include <Base/Compiler.h>
#include <ReflectionTestFixtures/ReflectionTestFixtures.module.generated.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::level_script_test {

bool RegisterLevelScriptSceneTypes(ModuleRegistration& modules) noexcept {
    return RegisterGameplayTypes(modules).IsOk() &&
           generated::ReflectionTestFixtures::RegisterModuleTypes(modules).IsOk();
}

} // namespace rocks::level_script_test

#endif // ROCKS_WITH_EDITOR_DATA
