#include "SettingsEditorTestFixture.h"

#include <SettingsEditor/SettingsEditor.module.generated.h>
#include <WorldTestFixtures/WorldTestFixtures.module.generated.h>

// 설정 화면 시험 fixture의 형식 등록이다(SettingsEditorTestFixture.h). 모듈 생성 헤더는 번역 단위만
// 포함한다.
namespace rocks::settings_editor_test {

SettingsFixture::SettingsFixture(const config::ConfigContextOptions& options) noexcept
    : types(allocator), registration(types, allocator), editorRegistration(types, allocator),
      names(allocator), objects(allocator, types, {0x53455454, 1}, MakeRegistryOptions(names)) {
    REQUIRE(names.Initialize());
    REQUIRE(generated::WorldTestFixtures::RegisterModuleTypes(registration));
    REQUIRE(generated::SettingsEditor::RegisterModuleTypes(editorRegistration));
    auto made = UniquePtr<config::ConfigContext>::TryMake(allocator, allocator, objects, options);
    REQUIRE(made);
    config = Move(made.Value());
    REQUIRE(config->Initialize());
    REQUIRE(config->RegisterSettings<world_fixture::SettingsProbeEditor>());
    REQUIRE(config->RegisterSettings<world_fixture::SettingsProbeRules>());
    REQUIRE(config->RegisterSettings<world_fixture::SettingsProbeRender>());
    REQUIRE(config->RegisterSettings<world_fixture::SettingsProbeHidden>());
    REQUIRE(config->Sync());
}

SettingsFixture::~SettingsFixture() noexcept {
    config = nullptr;
    REQUIRE(objects.Shutdown(objects.OwnerAccess()));
    CHECK(editorRegistration.Unregister());
    CHECK(registration.Unregister());
    CHECK(names.Shutdown());
    CHECK(types.Shutdown());
}

} // namespace rocks::settings_editor_test
