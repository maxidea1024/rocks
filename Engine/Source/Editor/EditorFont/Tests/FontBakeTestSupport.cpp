#include "FontBakeTestSupport.h"

#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include <EditorFont/EditorFont.module.generated.h>

namespace rocks::font_test {

bool RegisterFontEditorTypes(ModuleRegistration& modules) noexcept {
    return static_cast<bool>(generated::EditorFont::RegisterModuleTypes(modules));
}

} // namespace rocks::font_test

#endif // ROCKS_WITH_EDITOR_DATA
