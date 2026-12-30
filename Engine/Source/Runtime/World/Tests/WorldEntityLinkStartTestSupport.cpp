#include "WorldEntityLinkStartTestSupport.h"

#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::world_entity_link_start {

bool RegisterStartTypes(ModuleRegistration& modules) noexcept {
    return static_cast<bool>(generated::WorldTestFixtures::RegisterModuleTypes(modules));
}

} // namespace rocks::world_entity_link_start
