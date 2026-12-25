#include "SettingsEditorTestFixture.h"

#include <SettingsEditor/SettingsEditor.module.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

namespace rocks::settings_editor_test {

Result<void> RegisterTestTypes(ModuleRegistration& fixtures, ModuleRegistration& editor) noexcept {
    if (auto registered = generated::WorldTestFixtures::RegisterModuleTypes(fixtures);
        !registered) {
        return registered;
    }

    return generated::SettingsEditor::RegisterModuleTypes(editor);
}

} // namespace rocks::settings_editor_test
