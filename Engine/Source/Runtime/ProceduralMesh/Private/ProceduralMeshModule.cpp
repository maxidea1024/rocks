#include <Core/Module/ModuleEntry.h>
#include <ProceduralMesh/ProceduralMesh.module.generated.h>
#include <ProceduralMesh/ProceduralMeshModule.h>

namespace rocks {
namespace {

// ProceduralMesh 모듈의 수명 객체다(Docs/Design/ModuleLoader 3.1절). 형식 말고 올릴 것이 없다.
class ProceduralMeshModule final : public ModuleImplementation {};

} // namespace

Result<void> RegisterProceduralMeshTypes(ModuleRegistration& registration) noexcept {
    return generated::ProceduralMesh::RegisterModuleTypes(registration);
}

} // namespace rocks

ROCKS_IMPLEMENT_MODULE(rocks::ProceduralMeshModule, ProceduralMesh)
