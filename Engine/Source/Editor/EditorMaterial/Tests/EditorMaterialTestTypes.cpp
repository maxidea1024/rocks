#include "EditorMaterialTestTypes.h"

#include <EditorMaterial/EditorMaterial.module.generated.h>

namespace rocks::editor_material_types_test {

bool RegisterEditorMaterialTypes(ModuleRegistration& modules) noexcept {
    return static_cast<bool>(generated::EditorMaterial::RegisterModuleTypes(modules));
}

} // namespace rocks::editor_material_types_test
