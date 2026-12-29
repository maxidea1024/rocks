#include <Base/Compiler.h>

#if ROCKS_WITH_EDITOR_DATA

#include "InputEditorCVars.h"

#include <Config/CVar.h>
#include <Config/ConfigContext.h>

namespace rocks::editor {

namespace {

constinit CVar<bool> ValidateMappingNamesVar =
    cvar::Var("input.editor.validate_mapping_names", true)
        .Help("Refuse a mapping name in the input editors when another open input action or input "
              "context already uses it (UE EnhancedInput.Editor.EnableMappingNameValidation).");

} // namespace

Result<void> RegisterInputEditorCVars(config::ConfigContext& context) noexcept {
    return context.Register(ValidateMappingNamesVar);
}

bool ValidatesMappingNames() noexcept {
    return config::detail::CurrentBinding().snapshot == nullptr || ValidateMappingNamesVar.Get();
}

} // namespace rocks::editor

#endif // ROCKS_WITH_EDITOR_DATA
