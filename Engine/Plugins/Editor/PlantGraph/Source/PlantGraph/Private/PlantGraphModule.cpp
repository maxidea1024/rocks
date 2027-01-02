// PlantGraph 모듈의 진입점과 형식 등록이다(Docs/Design/Foliage 15.3절).
#include <Core/Module/ModuleEntry.h>
#include <PlantGraph/PlantGraph.module.generated.h>
#include <PlantGraph/PlantGraphModule.h>

namespace rocks {

Result<void> RegisterPlantGraphTypes(ModuleRegistration& registration) noexcept {
    return generated::PlantGraph::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::DefaultModuleImplementation, PlantGraph)
