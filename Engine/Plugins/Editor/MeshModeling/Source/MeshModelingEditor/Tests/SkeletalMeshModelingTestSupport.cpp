#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "SkeletalMeshModelingTestSupport.h"

#include <MeshModelingTools/MeshModelingTools.module.generated.h>

namespace skeletal_mesh_modeling_test {

bool RegisterToolTypes(ModuleRegistration& modules) noexcept {
    return generated::MeshModelingTools::RegisterModuleTypes(modules).IsOk();
}

} // namespace skeletal_mesh_modeling_test

#endif // ROCKS_WITH_EDITOR_DATA
