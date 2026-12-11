#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>
#include "PrefabPlacementTestScene.h"

// 프리팹 배치 시험 공용 장면의 모듈 등록이다(PrefabPlacementTestScene.h).
namespace rocks::prefab_placement_test {

Result<void> RegisterPlacementFixtureTypes(ModuleRegistration& modules) noexcept {
    return generated::WorldTestFixtures::RegisterModuleTypes(modules);
}

} // namespace rocks::prefab_placement_test
