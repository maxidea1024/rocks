#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include "PrefabOverrideTestScene.h"

// 프리팹 override 시험 공용 장면의 모듈 등록이다(PrefabOverrideTestScene.h).
namespace rocks::prefab_override_test {

Result<void> RegisterSceneFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

} // namespace rocks::prefab_override_test
