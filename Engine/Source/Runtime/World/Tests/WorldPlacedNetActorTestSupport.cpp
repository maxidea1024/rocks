#include "WorldPlacedNetActorTestSupport.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::world_placed_net_actor_test {

bool RegisterRosterTypes(ModuleRegistration& modules) noexcept {
    return RegisterWorldTypes(modules).IsOk() &&
           generated::WorldTestFixtures::RegisterModuleTypes(modules).IsOk();
}

} // namespace rocks::world_placed_net_actor_test
