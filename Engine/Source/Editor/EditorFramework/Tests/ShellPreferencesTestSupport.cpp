#include "ShellPreferencesTestSupport.h"

#include <EditorBackend/EditorBackend.module.generated.h>

namespace rocks::shell_preferences_test {

Result<void> RegisterPreferencesTypes(ModuleRegistration& modules) noexcept {
    return generated::EditorBackend::RegisterModuleTypes(modules);
}

} // namespace rocks::shell_preferences_test
