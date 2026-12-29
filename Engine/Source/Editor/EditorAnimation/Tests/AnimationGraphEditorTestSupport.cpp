#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "AnimationGraphEditorTestBench.h"

#include <EditorBackend/EditorBackend.module.generated.h>

namespace rocks::editor::animation_graph_editor_test_support {

Result<void> RegisterEditorBackendTypes(ModuleRegistration& modules) noexcept {
    return generated::EditorBackend::RegisterModuleTypes(modules);
}

} // namespace rocks::editor::animation_graph_editor_test_support

#endif // ROCKS_WITH_EDITOR_DATA
