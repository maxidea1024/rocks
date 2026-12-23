#include "SettingsEditorTestFixture.h"

#include <SettingsEditor/SettingsEditor.module.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 모듈 생성 헤더는 타입 등록 함수의 선언만 담으므로 등록을 부르는 소스만 포함한다.
namespace rocks::settings_editor_test {

Result<void> RegisterFixtureTypes(ModuleRegistration& fixtures,
                                  ModuleRegistration& editor) noexcept {
    if (auto registered = generated::WorldTestFixtures::RegisterModuleTypes(fixtures);
        !registered) {
        return registered;
    }

    return generated::SettingsEditor::RegisterModuleTypes(editor);
}

} // namespace rocks::settings_editor_test
