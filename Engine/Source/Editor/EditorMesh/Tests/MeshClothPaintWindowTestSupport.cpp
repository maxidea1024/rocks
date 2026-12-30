#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "MeshClothPaintWindowTestSupport.h"

#include <EditorMesh/EditorMesh.module.generated.h>
#include <SettingsEditor/SettingsEditor.module.generated.h>

namespace mesh_cloth_paint_window_test {

Result<void> RegisterPaintSettingsTypes(ModuleRegistration& registration) noexcept {
    if (auto mesh = generated::EditorMesh::RegisterModuleTypes(registration); !mesh) {
        return mesh;
    }

    return generated::SettingsEditor::RegisterModuleTypes(registration);
}

} // namespace mesh_cloth_paint_window_test

#endif // ROCKS_WITH_EDITOR_DATA
