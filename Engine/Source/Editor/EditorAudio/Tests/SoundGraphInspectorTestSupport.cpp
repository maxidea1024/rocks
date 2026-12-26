#include "SoundGraphInspectorTestSupport.h"

#include <Base/Compiler.h>
#include <EditorBackend/EditorBackend.module.generated.h>

#if ROCKS_WITH_EDITOR_DATA

namespace rocks::sound_graph_editor_test {

Result<void> RegisterEditorBackendTypes(ModuleRegistration& modules) noexcept {
    return generated::EditorBackend::RegisterModuleTypes(modules);
}

} // namespace rocks::sound_graph_editor_test

#endif // ROCKS_WITH_EDITOR_DATA
